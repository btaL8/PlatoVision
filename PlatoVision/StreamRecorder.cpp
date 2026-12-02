#include "StreamRecorder.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
}

namespace
{
    constexpr AVRational microseconds{1, 1'000'000};
    // Bound memory if no frame decodes, for example on a corrupt stream.
    constexpr std::size_t maxPending = 600;

    // Collect the SPS and PPS units of an Annex B packet, with start codes.
    std::vector<std::uint8_t> parameterSets(const AVPacket* packet)
    {
        std::vector<std::uint8_t> sets;
        const std::uint8_t* data = packet->data;
        const int size = packet->size;
        int i = 0;
        auto nextStart = [&](int from) -> int
        {
            for (int k = from; k + 3 <= size; ++k)
                if (data[k] == 0 && data[k + 1] == 0 && data[k + 2] == 1)
                    return k;
            return size;
        };
        i = nextStart(0);
        while (i < size)
        {
            const int begin = i + 3;
            int end = nextStart(begin);
            const int next = end;
            // A four-byte start code leaves a zero at the end of this unit.
            while (end > begin && data[end - 1] == 0)
                --end;
            if (begin < end)
            {
                const int type = data[begin] & 0x1F;
                if (type == 7 || type == 8)
                {
                    static const std::uint8_t startCode[] = {0, 0, 0, 1};
                    sets.insert(sets.end(), startCode, startCode + 4);
                    sets.insert(sets.end(), data + begin, data + end);
                }
            }
            i = next;
        }
        return sets;
    }

    std::int64_t hostMicroseconds()
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
}

StreamRecorder::StreamRecorder(std::filesystem::path path) : path_(std::move(path))
{
}

StreamRecorder::~StreamRecorder()
{
    if (format_)
    {
        if (held_ && !failed_)
        {
            held_->duration = lastDuration_ > 0 ? lastDuration_ : 1;
            flushHeld();
        }
        av_packet_free(&held_);
        if (headerWritten_)
            av_write_trailer(format_);
        if (!(format_->oformat->flags & AVFMT_NOFILE))
            avio_closep(&format_->pb);
        avformat_free_context(format_);
    }
    for (auto* packet : pending_)
        av_packet_free(&packet);
    if (!headerWritten_)
        return;
    // Players read a standard MP4 more reliably than the fragmented one.
    std::error_code error;
    if (remux(partPath(), path_))
    {
        std::filesystem::remove(partPath(), error);
        std::cout << "Recording saved: " << path_.string() << " (" << written_ << " frames)\n";
    }
    else
        std::cout << "Recording saved as " << partPath().string() << " (" << written_ << " frames)\n";
}

std::filesystem::path StreamRecorder::partPath() const
{
    auto part = path_;
    part.replace_extension(".part.mp4");
    return part;
}

bool StreamRecorder::remux(const std::filesystem::path& from, const std::filesystem::path& to)
{
    AVFormatContext* input = nullptr;
    AVFormatContext* output = nullptr;
    bool ok = false;
    const std::string in = from.string(), out = to.string();
    if (avformat_open_input(&input, in.c_str(), nullptr, nullptr) >= 0 &&
        avformat_find_stream_info(input, nullptr) >= 0 && input->nb_streams == 1 &&
        avformat_alloc_output_context2(&output, nullptr, "mp4", out.c_str()) >= 0)
    {
        AVStream* source = input->streams[0];
        AVStream* target = avformat_new_stream(output, nullptr);
        if (target && avcodec_parameters_copy(target->codecpar, source->codecpar) >= 0)
        {
            target->codecpar->codec_tag = 0;
            target->time_base = source->time_base;
            AVDictionary* options = nullptr;
            av_dict_set(&options, "movflags", "faststart", 0);
            ok = avio_open(&output->pb, out.c_str(), AVIO_FLAG_WRITE) >= 0 &&
                avformat_write_header(output, &options) >= 0;
            av_dict_free(&options);
            AVPacket* packet = av_packet_alloc();
            while (ok && packet && av_read_frame(input, packet) >= 0)
            {
                av_packet_rescale_ts(packet, source->time_base, target->time_base);
                packet->stream_index = target->index;
                packet->pos = -1;
                ok = av_interleaved_write_frame(output, packet) >= 0;
                av_packet_unref(packet);
            }
            av_packet_free(&packet);
            ok = ok && av_write_trailer(output) >= 0;
        }
    }
    if (output)
    {
        if (output->pb)
            avio_closep(&output->pb);
        avformat_free_context(output);
    }
    avformat_close_input(&input);
    if (!ok)
    {
        std::error_code error;
        std::filesystem::remove(to, error);
    }
    return ok;
}

void StreamRecorder::fail(const char* step, int error)
{
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(error, message, sizeof(message));
    std::cerr << "Recording stopped (" << step << "): " << message << '\n';
    failed_ = true;
}

void StreamRecorder::add(const AVPacket* packet)
{
    if (failed_ || !packet || packet->size <= 0)
        return;
    AVPacket* copy = av_packet_clone(packet);
    if (!copy)
    {
        fail("copy packet", AVERROR(ENOMEM));
        return;
    }
    if (copy->pts == AV_NOPTS_VALUE)
    {
        const auto now = hostMicroseconds();
        if (hostEpoch_ < 0)
            hostEpoch_ = now;
        copy->pts = now - hostEpoch_;
    }
    if (!headerWritten_)
    {
        if (pending_.size() >= maxPending)
        {
            AVPacket* oldest = pending_.front();
            pending_.pop_front();
            av_packet_free(&oldest);
        }
        pending_.push_back(copy);
        if (width_ > 0)
            open();
        return;
    }
    write(copy);
}

void StreamRecorder::setFrameSize(int width, int height)
{
    if (headerWritten_ || failed_ || width <= 0 || height <= 0)
        return;
    width_ = width;
    height_ = height;
    open();
}

void StreamRecorder::open()
{
    // The MP4 sample description needs the parameter sets of a keyframe.
    std::vector<std::uint8_t> extradata;
    while (!pending_.empty())
    {
        extradata = parameterSets(pending_.front());
        if (!extradata.empty())
            break;
        AVPacket* skipped = pending_.front();
        pending_.pop_front();
        av_packet_free(&skipped);
    }
    if (extradata.empty())
        return;

    std::filesystem::create_directories(path_.parent_path().empty() ? "." : path_.parent_path());
    // Write fragments while recording, so an interrupted run keeps a usable file.
    const std::string file = partPath().string();
    int ret = avformat_alloc_output_context2(&format_, nullptr, "mp4", file.c_str());
    if (ret < 0 || !format_)
    {
        fail("create file", ret < 0 ? ret : AVERROR_UNKNOWN);
        return;
    }
    stream_ = avformat_new_stream(format_, nullptr);
    if (!stream_)
    {
        fail("create stream", AVERROR(ENOMEM));
        return;
    }
    auto* par = stream_->codecpar;
    par->codec_type = AVMEDIA_TYPE_VIDEO;
    par->codec_id = AV_CODEC_ID_H264;
    par->width = width_;
    par->height = height_;
    par->extradata = static_cast<std::uint8_t*>(
        av_mallocz(extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (!par->extradata)
    {
        fail("store parameter sets", AVERROR(ENOMEM));
        return;
    }
    std::memcpy(par->extradata, extradata.data(), extradata.size());
    par->extradata_size = static_cast<int>(extradata.size());
    // The capture timestamps are microseconds. Keep them without rounding.
    stream_->time_base = microseconds;

    ret = avio_open(&format_->pb, file.c_str(), AVIO_FLAG_WRITE);
    if (ret < 0)
    {
        fail("open file", ret);
        return;
    }
    AVDictionary* options = nullptr;
    av_dict_set(&options, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
    ret = avformat_write_header(format_, &options);
    av_dict_free(&options);
    if (ret < 0)
    {
        fail("write header", ret);
        return;
    }
    headerWritten_ = true;
    std::cout << "Recording to " << path_.string() << '\n';
    while (!pending_.empty() && !failed_)
    {
        AVPacket* packet = pending_.front();
        pending_.pop_front();
        write(packet);
    }
}

void StreamRecorder::write(AVPacket* packet)
{
    // Start at a keyframe so every player can decode the first frame.
    if (!sawKeyframe_ && !(packet->flags & AV_PKT_FLAG_KEY) && parameterSets(packet).empty())
    {
        av_packet_free(&packet);
        return;
    }
    sawKeyframe_ = true;
    if (firstPts_ < 0)
        firstPts_ = packet->pts;
    const auto pts = av_rescale_q(packet->pts - firstPts_, microseconds, stream_->time_base);
    if (pts <= lastDts_)
    {
        av_packet_free(&packet);
        return;
    }
    packet->pts = packet->dts = pts;
    packet->stream_index = stream_->index;
    lastDts_ = pts;
    // Hold each frame until the next one arrives, so it is written with its
    // exact display duration. Players then keep the capture cadence.
    if (held_)
    {
        held_->duration = pts - held_->pts;
        lastDuration_ = held_->duration;
        flushHeld();
    }
    held_ = packet;
}

void StreamRecorder::flushHeld()
{
    if (!held_)
        return;
    const int ret = av_write_frame(format_, held_);
    av_packet_free(&held_);
    if (ret < 0)
        fail("write frame", ret);
    else
        ++written_;
}
