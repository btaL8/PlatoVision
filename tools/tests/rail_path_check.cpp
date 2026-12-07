// Redraw the cue ball's guide from a shot's starting state with the rebound
// law alone (no live learning, no other balls), to compare with the guide
// that was drawn live and with the rails the ball really touched.
//
//   rail_path_check <shots.csv> [approved.profile] > paths.csv
//
// With a profile, the table is adjusted as the live pipeline adjusts it when
// the profile matches the table (TableGeometry::build).
//
// Each input row (no header):
//   key,rect_x,rect_y,rect_w,rect_h,{pocket_x,pocket_y,pocket_r}x6,start_x,start_y,aim_deg,power,spin_x
// with power empty when the charge was not read. aim_deg is the image angle
// of the aim (x right, y down), as in motions.csv.
// Each output row: key,order,event,wall,x,y -- order 0 is the start, then
// every end of a drawn leg (event wall, ball, pocket, rest or end; wall 0 left,
// 1 right, 2 top, 3 bottom, -1 otherwise).

#include "LivePhysicsCalibrator.h"
#include "PhysicsEngine.h"
#include "TableGeometry.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    int wallOf(cv::Point2f normal)
    {
        if (normal.x > 0.5f) return 0;
        if (normal.x < -0.5f) return 1;
        if (normal.y > 0.5f) return 2;
        if (normal.y < -0.5f) return 3;
        return -1;
    }

    const char* eventName(CollisionType type)
    {
        switch (type)
        {
        case CollisionType::Cushion: return "wall";
        case CollisionType::Ball: return "ball";
        case CollisionType::Pocket: return "pocket";
        case CollisionType::Rest: return "rest";
        default: return "end";
        }
    }
}

int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3)
    {
        std::cerr << "usage: rail_path_check <shots.csv> [approved.profile] > paths.csv\n";
        return 2;
    }
    std::shared_ptr<const LivePhysicsProfile> profile;
    if (argc == 3)
    {
        profile = LivePhysicsProfile::load(argv[2]);
        if (!profile)
        {
            std::cerr << "cannot read profile " << argv[2] << '\n';
            return 1;
        }
    }
    std::ifstream in(argv[1]);
    if (!in)
    {
        std::cerr << "cannot open " << argv[1] << '\n';
        return 1;
    }
    std::cout << "key,order,event,wall,x,y\n";
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty())
            continue;
        std::vector<std::string> f;
        std::stringstream ss(line);
        for (std::string cell; std::getline(ss, cell, ',');)
            f.push_back(cell);
        if (line.back() == ',')
            f.emplace_back();
        if (f.size() != 1 + 4 + 18 + 5)
        {
            std::cerr << "skipped row with " << f.size() << " fields: " << f[0] << '\n';
            continue;
        }
        const cv::Rect rect(std::stoi(f[1]), std::stoi(f[2]), std::stoi(f[3]), std::stoi(f[4]));
        std::vector<DetectedPocket> pockets;
        for (int i = 0; i < 6; ++i)
        {
            DetectedPocket p;
            p.center = {std::stof(f[5 + 3 * i]), std::stof(f[6 + 3 * i])};
            p.radius = std::stof(f[7 + 3 * i]);
            p.confidence = 1.0f;
            pockets.push_back(p);
        }
        const float radius = TableGeometry::drawnBallRadius(rect);
        const bool useProfile = profile && profile->matches(rect, radius);
        const auto table = TableGeometry{}.build(rect, pockets, radius, useProfile ? profile.get() : nullptr);
        DetectedBall cue;
        cue.center = {std::stof(f[23]), std::stof(f[24])};
        cue.radius = radius;
        cue.confidence = 1.0f;
        cue.isCueBall = true;
        const double angle = std::stod(f[25]) * CV_PI / 180.0;
        DetectedAim aim;
        aim.start = cue.center;
        aim.direction = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
        aim.end = aim.start + aim.direction * 200.0f;
        aim.angle = static_cast<float>(std::stod(f[25]));
        aim.confidence = 1.0f;
        aim.valid = true;
        std::optional<float> power;
        if (!f[26].empty())
            power = std::stof(f[26]);
        const float spin = f[27].empty() ? 0.0f : std::stof(f[27]);
        const auto result = PhysicsEngine{}.predict(table, {cue}, aim, power, PredictionScope::CueAndObject,
            useProfile ? profile.get() : nullptr, spin, nullptr);
        if (!table.valid || !result.valid)
        {
            std::cout << f[0] << ",0,invalid,-1,,\n";
            continue;
        }
        std::cout << f[0] << ",0,start,-1," << cue.center.x << ',' << cue.center.y << '\n';
        int order = 1;
        for (const auto& leg : result.cuePath)
        {
            std::cout << f[0] << ',' << order++ << ',' << eventName(leg.endType) << ','
                      << (leg.endType == CollisionType::Cushion ? wallOf(leg.contactNormal) : -1) << ','
                      << leg.end.x << ',' << leg.end.y << '\n';
        }
    }
    return 0;
}
