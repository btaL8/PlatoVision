// Rail rebounds of the cue ball after it has hit another ball, from tracks.
//
//   post_contact_rebounds <tracks.csv>... > rebounds.csv
//
// Every earlier rebound check stops at the cue ball's first ball contact.
// After that contact the engine traces the cue ball without the measured
// first-rebound laws (they are tied to the stroke's first rail), so a
// rebound there is a plain mirror plus the side-spin turn. This tool
// measures those rebounds and feeds each measured incoming direction to
// ReboundCalibration in several ways, so they can be compared on recordings
// the choice was not made on:
//
//   current     what PhysicsEngine draws now: adjustDirection without a
//               first normal (a mirror) and applySideSpin with the number of
//               rails the cue ball touched before this one in the shot
//   first       the rebound treated as a stroke's first rail: the measured
//               first-rebound law and the first-contact spin response
//   continued   the rebound law as if the ball contact had not happened:
//               the shot's rail count and its first rail
//
// Legs are runs of cue samples farther than 1.5 radii from every cushion
// line; the rail between two legs is the nearest cushion. Incoming and
// outgoing directions come from up to six samples next to the rail and must
// span three radii. Slopes are tangent over normal components in the rail's
// tangent (n.y, -n.x), the frame applySideSpin works in.
//
// 2026-12-03, four recordings, 14 rebounds: mean |error| plain mirror 5.18,
// current 3.84, first 3.75, continued 3.97 degrees. No law is clearly
// better than the current one, so the engine was left as it is.

#include "ReboundCalibration.h"
#include "TableGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    struct Sample { double time; cv::Point2d position; };

    struct Shot
    {
        std::string recording;
        int id = 0;
        cv::Rect table;
        double radius = 0.0, power = -1.0;
        std::optional<cv::Point2f> tip;
        std::map<int, cv::Point2d> rest;
        int cue = -1;
        std::vector<Sample> cueSamples;
    };

    std::vector<std::string> split(const std::string& line)
    {
        std::vector<std::string> out;
        std::stringstream s(line);
        std::string f;
        while (std::getline(s, f, ','))
            out.push_back(f);
        return out;
    }

    // Pocket layout of the recorded portrait table, scaled to the detected
    // rectangle (as in fit_ball_physics).
    std::vector<DetectedPocket> pockets(const cv::Rect& table)
    {
        const double rx = 191, ry = 638, rw = 697, rh = 1360;
        const double ref[6][3] = {{199.44, 644.35, 40.83}, {877.98, 644.36, 40.82}, {199.43, 1988.26, 40.80},
            {878.01, 1988.24, 40.85}, {180.63, 1316.21, 34.77}, {896.83, 1316.16, 34.84}};
        std::vector<DetectedPocket> out;
        for (const auto& p : ref)
            out.push_back({{float(table.x + (p[0] - rx) * table.width / rw), float(table.y + (p[1] - ry) * table.height / rh)},
                float(p[2] * table.width / rw), 1.0f});
        return out;
    }

    std::vector<Shot> load(const std::string& file)
    {
        std::ifstream in(file);
        std::string line;
        std::map<int, Shot> shots;
        std::map<int, std::vector<std::pair<int, Sample>>> samples;
        const auto slash = file.find_last_of("/\\");
        const std::string name = slash == std::string::npos ? file : file.substr(slash + 1);
        while (std::getline(in, line))
        {
            const auto f = split(line);
            if (f.empty() || f.size() < 2 || f[1] == "id" || f[1] == "shot")
                continue;
            if (f[0] == "shot" && f.size() >= 12)
            {
                Shot s;
                s.recording = name;
                s.id = std::stoi(f[1]);
                s.table = {std::stoi(f[3]), std::stoi(f[4]), std::stoi(f[5]), std::stoi(f[6])};
                s.radius = std::stod(f[7]);
                s.power = std::stod(f[8]);
                if (f[9] != "nan" && f[10] != "nan")
                    s.tip = cv::Point2f(std::stof(f[9]), std::stof(f[10]));
                shots[s.id] = s;
            }
            else if (f[0] == "ball" && f.size() >= 9)
            {
                auto& s = shots[std::stoi(f[1])];
                const int b = std::stoi(f[2]);
                s.rest[b] = {std::stod(f[4]), std::stod(f[5])};
                if (f[3] == "1")
                    s.cue = b;
            }
            else if (f[0] == "pos" && f.size() >= 7)
                samples[std::stoi(f[1])].push_back({std::stoi(f[2]), {std::stod(f[3]), {std::stod(f[4]), std::stod(f[5])}}});
        }
        std::vector<Shot> out;
        for (auto& [id, s] : shots)
        {
            if (s.cue < 0 || s.radius <= 0.0)
                continue;
            for (const auto& [ball, sample] : samples[id])
                if (ball == s.cue)
                    s.cueSamples.push_back(sample);
            std::sort(s.cueSamples.begin(), s.cueSamples.end(),
                [](const Sample& a, const Sample& b) { return a.time < b.time; });
            out.push_back(std::move(s));
        }
        return out;
    }

    double slope(cv::Point2f d, cv::Point2f n)
    {
        const cv::Point2f t(n.y, -n.x);
        return double(d.dot(t)) / (std::max)(1e-6, double(d.dot(n)));
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: post_contact_rebounds <tracks.csv>...\n";
        return 2;
    }
    std::printf("recording,shot,post_index,prior_rails,power,spin,tip_y,cut_deg,speed,angle_in,normal_x,normal_y,"
                "slope_measured,slope_mirror,slope_current,slope_first,slope_continued\n");
    int count = 0;
    for (int a = 1; a < argc; ++a)
    {
        for (const auto& shot : load(argv[a]))
        {
            const double R = shot.radius;
            const auto& cue = shot.cueSamples;
            if (cue.size() < 10)
                continue;
            TableGeometry geometry;
            const auto table = geometry.build(shot.table, pockets(shot.table), float(R));
            const auto pocketList = pockets(shot.table);
            auto nearestCushion = [&](cv::Point2d p, cv::Point2f& normal)
            {
                double best = 1e18;
                for (const auto& c : table.cushions)
                {
                    const cv::Point2d s(c.start), d = cv::Point2d(c.end) - s;
                    const double t = std::clamp((p - s).dot(d) / d.dot(d), 0.0, 1.0);
                    const double dist = cv::norm(p - (s + d * t));
                    if (dist < best)
                    {
                        best = dist;
                        normal = c.normal;
                    }
                }
                return best;
            };

            // The first ball contact: a cue sample within 2.3 radii of a
            // resting ball's spot.
            std::size_t contact = cue.size();
            int target = -1;
            for (std::size_t i = 0; i < cue.size() && target < 0; ++i)
                for (const auto& [b, p] : shot.rest)
                    if (b != shot.cue && cv::norm(cue[i].position - p) < 2.3 * R)
                    {
                        contact = i;
                        target = b;
                        break;
                    }
            if (target < 0 || contact < 3 || contact + 6 >= cue.size())
                continue;

            // Rails before the contact, and the first of them.
            int priorRails = 0;
            std::optional<cv::Point2f> shotFirstNormal;
            bool inZone = false;
            for (std::size_t i = 0; i < contact; ++i)
            {
                cv::Point2f n;
                const bool zone = nearestCushion(cue[i].position, n) < 1.5 * R;
                if (zone && !inZone)
                {
                    ++priorRails;
                    if (!shotFirstNormal)
                        shotFirstNormal = n;
                }
                inZone = zone;
            }

            // The cut at the contact: the incoming direction over the last
            // samples against the line to the struck ball.
            const auto inA = cue[contact - (std::min<std::size_t>)(contact, 4)].position, inB = cue[contact - 1].position;
            double cut = std::nan("");
            if (cv::norm(inB - inA) > 1e-6)
            {
                const cv::Point2d d = (inB - inA) * (1.0 / cv::norm(inB - inA));
                const cv::Point2d centers = shot.rest.at(target) - inB;
                if (cv::norm(centers) > 1e-6)
                    cut = std::acos(std::clamp(d.dot(centers * (1.0 / cv::norm(centers))), -1.0, 1.0)) * 180.0 / CV_PI;
            }

            // Legs after the contact, until the cue ball nears another ball
            // or a pocket mouth.
            struct Leg { std::vector<const Sample*> samples; };
            std::vector<Leg> legs(1);
            std::vector<cv::Point2f> normals;
            inZone = false;
            for (std::size_t i = contact + 1; i < cue.size(); ++i)
            {
                const auto& s = cue[i];
                bool stop = false;
                for (const auto& [b, p] : shot.rest)
                    if (b != shot.cue && b != target && cv::norm(s.position - p) < 2.3 * R)
                        stop = true;
                for (const auto& pocket : pocketList)
                    if (cv::norm(cv::Point2f(s.position) - pocket.center) < pocket.radius + 1.5 * R)
                        stop = true;
                if (stop)
                    break;
                cv::Point2f n;
                const bool zone = nearestCushion(s.position, n) < 1.5 * R;
                if (zone && !inZone)
                {
                    normals.push_back(n);
                    legs.emplace_back();
                }
                inZone = zone;
                if (!zone)
                    legs.back().samples.push_back(&s);
            }

            ReboundCalibration::ReboundState currentState, continuedState;
            const std::optional<float> power = shot.power >= 0.0 ? std::optional<float>(float(shot.power)) : std::nullopt;
            const float spin = shot.tip ? shot.tip->x : 0.0f;
            for (std::size_t k = 0; k < normals.size() && k + 1 < legs.size(); ++k)
            {
                const auto& in = legs[k].samples;
                const auto& out = legs[k + 1].samples;
                if (in.size() < 3 || out.size() < 3)
                    break;
                const auto pA = in[in.size() - (std::min)(in.size(), std::size_t(6))]->position, pB = in.back()->position;
                const auto qA = out.front()->position, qB = out[(std::min)(out.size(), std::size_t(6)) - 1]->position;
                if (cv::norm(pB - pA) < 3.0 * R || cv::norm(qB - qA) < 3.0 * R)
                    break;
                const cv::Point2f n = normals[k];
                const cv::Point2f dirIn((pB - pA) * (1.0 / cv::norm(pB - pA)));
                const cv::Point2f dirOut((qB - qA) * (1.0 / cv::norm(qB - qA)));
                if (dirIn.dot(n) >= 0.0f || dirOut.dot(n) <= 0.0f)
                    break;
                const cv::Point2f mirror = dirIn - n * (2.0f * dirIn.dot(n));
                const int prior = priorRails + int(k);

                // What the engine draws now (tracePath with no first hit).
                auto current = ReboundCalibration::adjustDirection(mirror, n, int(k), nullptr, power, currentState);
                current = ReboundCalibration::applySideSpin(current, n, spin, prior);
                // As a stroke's first rail.
                ReboundCalibration::ReboundState fresh;
                auto first = ReboundCalibration::adjustDirection(mirror, n, 0, &n, power, fresh);
                first = ReboundCalibration::applySideSpin(first, n, spin, 0);
                // As if the ball contact had not happened.
                const cv::Point2f firstNormal = shotFirstNormal ? *shotFirstNormal : normals.front();
                auto continued = ReboundCalibration::adjustDirection(mirror, n, prior, &firstNormal, power, continuedState);
                continued = ReboundCalibration::applySideSpin(continued, n, spin, prior);

                const cv::Point2f t(n.y, -n.x);
                const double angleIn = std::abs(std::atan2(double(dirIn.dot(t)), double(-dirIn.dot(n)))) * 180.0 / CV_PI;
                const double speed = cv::norm(pB - pA) /
                    (std::max)(1e-6, in.back()->time - in[in.size() - (std::min)(in.size(), std::size_t(6))]->time) /
                    shot.table.height;
                std::printf("%s,%d,%zu,%d,%.3f,%.3f,%.3f,%.2f,%.3f,%.3f,%.0f,%.0f,%.5f,%.5f,%.5f,%.5f,%.5f\n",
                    shot.recording.c_str(), shot.id, k, prior, shot.power, spin, shot.tip ? shot.tip->y : 0.0f, cut,
                    speed, angleIn, n.x, n.y, slope(dirOut, n), slope(mirror, n), slope(current, n), slope(first, n),
                    slope(continued, n));
                ++count;
            }
        }
    }
    std::fprintf(stderr, "post-contact rebounds: %d\n", count);
    return 0;
}
