#pragma once

// Reader for the live-calibration shot files written by LivePhysicsCalibrator
// (schema plato-live-v1). Shared by the offline analysis tools.

#include "MotionTracker.h"
#include "PocketDetector.h"
#include "SpinIndicator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace shotfile
{
    constexpr double degrees = 180.0 / CV_PI;

    struct StoredContact
    {
        double timestamp = 0.0;
        int wall = -1;
        cv::Point2f impact, incoming, outgoing;
        int segment = -1;
    };

    // Legacy: no spin row, recorded under the centred-tip protocol.
    // Unknown: a spin row with label 0, so the tip was not read or labelled.
    enum class SpinSource { Legacy, Unknown, Keypad, Dial };

    struct Shot
    {
        std::filesystem::path path;
        cv::Rect rect;
        float radius = 0.0f;
        std::optional<float> power;
        double launch = 0.0;
        int spinKey = 0;
        std::optional<cv::Point2f> tip; // Dial reading in ball radii, right and up positive.
        float sideSpin = 0.0f;          // As the worker uses it: dial x, else keypad offset.
        SpinSource spinSource = SpinSource::Legacy;
        // Without a dial reading: seconds from the last confirmed reading to the
        // launch (negative when the dial was not read). Older files omit it.
        std::optional<double> dialAge;
        std::optional<cv::Point2f> staleTip;
        std::vector<DetectedPocket> pockets;
        std::vector<StoredContact> contacts;
        std::vector<MotionSample> points; // point and tail_point rows, in time order.
    };

    inline cv::Point2f normalForWall(int wall)
    {
        switch (wall)
        {
        case 0: return {1, 0};
        case 1: return {-1, 0};
        case 2: return {0, 1};
        case 3: return {0, -1};
        default: return {};
        }
    }

    inline int wallIndex(cv::Point2f normal)
    {
        for (int wall = 0; wall < 4; ++wall)
            if (normalForWall(wall) == normal)
                return wall;
        return -1;
    }

    inline const char* wallName(int wall)
    {
        static const char* names[] = {"left", "right", "top", "bottom"};
        return wall >= 0 && wall < 4 ? names[wall] : "?";
    }

    // Signed angle from the cushion normal, as written by LivePhysicsCalibrator.
    inline double angleFromNormal(cv::Point2f velocity, cv::Point2f normal)
    {
        const cv::Point2f tangent(std::abs(normal.y), std::abs(normal.x));
        return std::atan2(velocity.dot(tangent), std::abs(velocity.dot(normal))) * degrees;
    }

    inline std::vector<double> numbers(const std::string& line)
    {
        std::vector<double> values;
        std::stringstream stream(line);
        std::string field;
        std::getline(stream, field, ',');
        while (std::getline(stream, field, ','))
        {
            try { values.push_back(std::stod(field)); }
            catch (...) { values.push_back(std::nan("")); }
        }
        return values;
    }

    inline std::optional<Shot> read(const std::filesystem::path& path)
    {
        std::ifstream in(path);
        std::string line;
        if (!std::getline(in, line) || line.rfind("plato-live-v1", 0) != 0)
            return std::nullopt;

        Shot shot;
        shot.path = path;
        while (std::getline(in, line))
        {
            const auto kind = line.substr(0, line.find(','));
            const auto v = numbers(line);
            if (kind == "shot" && v.size() >= 13)
            {
                shot.rect = cv::Rect(int(v[0]), int(v[1]), int(v[2]), int(v[3]));
                shot.radius = static_cast<float>(v[4]);
                if (v[11] >= 0.0)
                    shot.power = static_cast<float>(v[11]);
                shot.launch = v[12];
            }
            else if (kind == "pocket" && v.size() >= 3)
                shot.pockets.push_back({{float(v[0]), float(v[1])}, float(v[2]), 1.0f});
            else if (kind == "contact" && v.size() >= 8)
                shot.contacts.push_back({v[0], int(v[1]), {float(v[2]), float(v[3])},
                    {float(v[4]), float(v[5])}, {float(v[6]), float(v[7])},
                    v.size() >= 11 ? int(v[10]) : -1});
            else if ((kind == "point" || kind == "tail_point") && v.size() >= 3)
                shot.points.push_back({{float(v[1]), float(v[2])}, v[0]});
            else if (kind == "spin" && !v.empty())
            {
                shot.spinKey = int(v[0]);
                shot.spinSource = SpinSource::Unknown;
            }
            else if (kind == "spin_tip" && v.size() >= 2)
                shot.tip = cv::Point2f(float(v[0]), float(v[1]));
            else if (kind == "spin_age" && !v.empty())
            {
                shot.dialAge = v[0];
                if (v.size() >= 3)
                    shot.staleTip = cv::Point2f(float(v[1]), float(v[2]));
            }
        }
        std::sort(shot.points.begin(), shot.points.end(), [](const MotionSample& a, const MotionSample& b)
            { return a.timestamp < b.timestamp; });
        shot.points.erase(std::unique(shot.points.begin(), shot.points.end(),
            [](const MotionSample& a, const MotionSample& b) { return a.timestamp == b.timestamp; }),
            shot.points.end());
        // Saved while the live window was 0.20 s: the last dial reading,
        // still current under dialFreshSeconds, is the shot's spin.
        if (!shot.tip && shot.staleTip && shot.dialAge && *shot.dialAge >= 0.0 &&
            *shot.dialAge <= dialFreshSeconds)
            shot.tip = shot.staleTip;
        // The worker uses the dial reading when present, else the keypad label.
        if (shot.tip)
        {
            shot.sideSpin = shot.tip->x;
            shot.spinSource = SpinSource::Dial;
        }
        else if (shot.spinKey)
        {
            shot.sideSpin = keypadSideSpin(shot.spinKey);
            shot.spinSource = SpinSource::Keypad;
        }
        if (shot.radius <= 0.0f || shot.points.size() < 3 || shot.pockets.size() != 6)
            return std::nullopt;
        return shot;
    }

    inline std::vector<std::filesystem::path> list(const std::filesystem::path& root)
    {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
            if (entry.is_regular_file() && entry.path().extension() == ".csv")
                files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        return files;
    }
}
