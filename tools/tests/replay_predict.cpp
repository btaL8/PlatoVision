// replay_predict <in.csv> <out.csv>: the engine's drawn cue and struck-ball paths for each stroke of the
// evaluation archive (tools/accuracy_eval.py scores them). No profile, no learning.
// In: key,cx,cy,dx,dy,power,side,vertical,ox,oy,radius[,balls x:y;x:y;...] (power < 0: none). With a ball list the
// other balls are placed too; the struck ball (ox,oy) is always placed. Table 190,638,698,1360 and the six pockets of the recorded layout. Out: key,object legs "x:y:type;...",
// cue legs.
#include "PhysicsEngine.h"
#ifdef WITH_ADVICE
#include "PowerAdvisor.h"
#endif
#include "TableGeometry.h"
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    std::ifstream in(argv[1]); std::ofstream out(argv[2]);
    const cv::Rect rect(190, 638, 698, 1360);
    const float P[6][3] = {{199.43f, 644.34f, 40.83f}, {878.00f, 644.35f, 40.84f}, {199.45f, 1988.26f, 40.78f},
                           {878.03f, 1988.29f, 40.86f}, {180.65f, 1316.22f, 34.76f}, {896.82f, 1316.15f, 34.85f}};
    std::vector<DetectedPocket> pockets;
    for (const auto& p : P) pockets.push_back({{p[0], p[1]}, p[2], 1.0f});
    std::string line;
    out << "key,object,cue\n";
    while (std::getline(in, line))
    {
        std::stringstream ss(line); std::vector<std::string> f; std::string v;
        while (std::getline(ss, v, ',')) f.push_back(v);
        if (f.size() < 11) continue;
        const float radius = std::stof(f[10]);
        const auto table = TableGeometry{}.build(rect, pockets, radius, nullptr);
        DetectedBall cue; cue.center = {std::stof(f[1]), std::stof(f[2])}; cue.radius = radius; cue.confidence = 1; cue.isCueBall = true;
        DetectedBall object; object.center = {std::stof(f[8]), std::stof(f[9])}; object.radius = radius; object.confidence = 1;
        DetectedAim aim; aim.start = cue.center; aim.direction = {std::stof(f[3]), std::stof(f[4])};
        aim.direction *= 1.0f / static_cast<float>(cv::norm(aim.direction)); aim.end = aim.start + aim.direction * 200.0f; aim.confidence = 1; aim.valid = true;
        const float p = std::stof(f[5]);
        const std::optional<float> power = p >= 0.0f ? std::optional<float>(p) : std::nullopt;
        std::vector<DetectedBall> balls{cue, object};
        if (f.size() > 11)
        {
            std::stringstream bs(f[11]); std::string item;
            while (std::getline(bs, item, ';'))
            {
                const auto colon = item.find(':');
                if (colon == std::string::npos) continue;
                DetectedBall b; b.center = {std::stof(item.substr(0, colon)), std::stof(item.substr(colon + 1))};
                b.radius = radius; b.confidence = 1;
                balls.push_back(b);
            }
        }
        const auto r = PhysicsEngine{}.predict(table, balls, aim, power, PredictionScope::CueAndObject, nullptr,
            std::stof(f[6]), nullptr, std::stof(f[7]));
        const auto legs = [](const std::vector<TrajectorySegment>& path)
        {
            std::ostringstream o;
            if (!path.empty()) o << path.front().start.x << ':' << path.front().start.y << ":0";
            for (const auto& s : path) o << ';' << s.end.x << ':' << s.end.y << ':' << static_cast<int>(s.endType);
            return o.str();
        };
#ifdef WITH_ADVICE
        PowerAdvisor advisor;
        const auto& a = advisor.advise(table, balls, aim, power, nullptr, std::stof(f[6]), nullptr, std::stof(f[7]));
        out << f[0] << ',' << a.valid << ',' << a.pocket << ',' << (a.best ? *a.best : -1.0f) << ',' << a.low << ','
            << a.high << ',' << a.adjustAim << ',' << a.lowConfidence << ',' << a.current.pocket << ','
            << a.current.entered << ',' << a.current.marginDegrees << ',' << confidentEntry(a.current, radius) << '\n';
        continue;
#endif
        out << f[0] << ',' << legs(r.objectPath) << ',' << legs(r.cuePath) << '\n';
    }
    return 0;
}
