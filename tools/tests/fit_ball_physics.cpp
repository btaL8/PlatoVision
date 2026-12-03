// Fit BallPhysics to the measured paths of every ball in recorded games, and
// check it on recordings it was not fitted to.
//
//   fit_ball_physics <tracks.csv>... [--all-spin] [--max-moving N] [--with-objects] [--draw dir]
//
// The tracks come from track_export. Each shot is simulated from the balls'
// resting places. The cue ball's launch velocity and the moment of the hit
// are fitted for each shot; the physics parameters and the offsets of the
// four rail lines are shared by every shot. Residuals are the distances
// between simulated and measured centers, in ball radii, at every measured
// frame of every ball, with a Huber loss so a mismatched detection cannot
// pull the fit.
//
// Validation leaves out one recording at a time: the parameters come from
// the others, the held-out shots get only their first 0.15 s to set the
// launch, and the rest of each path is a prediction.
//
// Shots without a dial reading are used only with --all-spin, and then as
// centered hits.

#include "BallPhysics.h"
#include "PhysicsEngine.h"
#include "ReboundCalibration.h"
#include "TableGeometry.h"

#include <ceres/ceres.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    struct Sample
    {
        double time;   // Seconds from the first frame of the shot.
        int ball;
        cv::Point2d position;
    };

    struct Shot
    {
        std::string recording;
        int id = 0;
        cv::Rect table;
        double radius = 0.0;
        double power = -1.0;
        std::optional<cv::Point2f> tip;
        std::vector<cv::Point2d> rest;
        int cue = -1;
        std::vector<Sample> samples;
        cv::Point2d launchVelocity; // From the first samples.
        bool endRest = false;       // The cue ball came to rest in view.
        double cueEnd = 0.0;        // Time of its last measured position.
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

    // Pocket layout of the recorded portrait table, scaled to the detected rectangle.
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

    // Rail offsets move the four rail lines, in ball radii, positive into the table.
    TableModel tableFor(const Shot& shot, const double* railOffsets)
    {
        TableGeometry geometry;
        auto model = geometry.build(shot.table, pockets(shot.table), float(shot.radius));
        for (auto& c : model.cushions)
        {
            int rail = c.normal.x > 0.5f ? 0 : c.normal.x < -0.5f ? 1 : c.normal.y > 0.5f ? 2 : 3;
            const cv::Point2f shift = c.normal * float(railOffsets[rail] * shot.radius);
            c.start += shift;
            c.end += shift;
        }
        return model;
    }

    std::vector<Shot> load(const std::vector<std::string>& files, bool allSpin, int maxMoving, bool withObjects)
    {
        std::vector<Shot> shots;
        std::map<std::string, int> skipped;
        for (const auto& file : files)
        {
            std::ifstream in(file);
            std::string line;
            std::map<int, Shot> byId;
            std::map<int, double> launch;
            std::map<int, std::map<int, int>> ballIndex;
            std::map<int, std::map<int, bool>> lost;
            while (std::getline(in, line))
            {
                const auto f = split(line);
                if (f.empty())
                    continue;
                if (f[0] == "shot" && f.size() >= 12)
                {
                    Shot s;
                    s.recording = file;
                    s.id = std::stoi(f[1]);
                    launch[s.id] = std::stod(f[2]);
                    s.table = {std::stoi(f[3]), std::stoi(f[4]), std::stoi(f[5]), std::stoi(f[6])};
                    s.radius = std::stod(f[7]);
                    s.power = std::stod(f[8]);
                    if (f[9] != "nan" && f[10] != "nan")
                        s.tip = cv::Point2f(std::stof(f[9]), std::stof(f[10]));
                    byId[s.id] = s;
                }
                else if (f[0] == "ball" && f.size() >= 6)
                {
                    auto& s = byId[std::stoi(f[1])];
                    ballIndex[s.id][std::stoi(f[2])] = int(s.rest.size());
                    if (f[3] == "1")
                        s.cue = int(s.rest.size());
                    s.rest.emplace_back(std::stod(f[4]), std::stod(f[5]));
                }
                else if (f[0] == "pos" && f.size() >= 6)
                {
                    const int id = std::stoi(f[1]);
                    auto& s = byId[id];
                    s.samples.push_back({std::stod(f[3]) - launch[id], ballIndex[id][std::stoi(f[2])],
                        {std::stod(f[4]), std::stod(f[5])}});
                }
                else if (f[0] == "end" && f.size() >= 5)
                {
                    const int id = std::stoi(f[1]);
                    auto& s = byId[id];
                    if (f[3] == "lost")
                        lost[id][std::stoi(f[2])] = true;
                    else if (ballIndex[id][std::stoi(f[2])] == s.cue)
                    {
                        s.endRest = true;
                        s.cueEnd = std::stod(f[4]) - launch[id];
                    }
                }
            }
            for (auto& [id, s] : byId)
            {
                if (s.cue < 0 || s.radius <= 0.0)
                    continue;
                if (!s.tip && !allSpin)
                {
                    ++skipped["no dial reading"];
                    continue;
                }
                // A real shot: the cue ball leaves fast and in a straight line.
                std::vector<Sample> early;
                for (const auto& p : s.samples)
                    if (p.ball == s.cue && p.time <= 0.12)
                        early.push_back(p);
                if (early.size() < 4)
                {
                    ++skipped["cue ball not tracked at launch"];
                    continue;
                }
                // The starting guess for the launch: the direction from the
                // rest spot to the first sample (a hard shot can reach a near
                // rail before the second frame, so a line through the first
                // samples can point anywhere), and the median frame-to-frame
                // speed, which a rail changes little.
                cv::Point2d direction = early.front().position - s.rest[s.cue];
                if (cv::norm(direction) < 0.5 * s.radius)
                    direction = early[1].position - s.rest[s.cue];
                std::vector<double> speeds;
                for (std::size_t k = 1; k < early.size(); ++k)
                    if (early[k].time > early[k - 1].time)
                        speeds.push_back(cv::norm(early[k].position - early[k - 1].position) / (early[k].time - early[k - 1].time));
                if (speeds.empty() || cv::norm(direction) <= 0.0)
                    continue;
                std::nth_element(speeds.begin(), speeds.begin() + speeds.size() / 2, speeds.end());
                const double speed = speeds[speeds.size() / 2];
                s.launchVelocity = direction * (speed / cv::norm(direction));
                if (speed < 0.3 * s.table.height)
                {
                    ++skipped["slow (ball in hand)"];
                    continue;
                }
                // A ball that reaches a pocket mouth drops or rattles in a way
                // the rail lines do not describe: its path ends there.
                std::map<int, double> pocketed;
                for (const auto& pocket : pockets(s.table))
                    for (const auto& p : s.samples)
                        if (cv::norm(cv::Point2f(p.position) - pocket.center) < pocket.radius + 1.5 * s.radius &&
                            (!pocketed.count(p.ball) || p.time < pocketed[p.ball]))
                            pocketed[p.ball] = p.time;
                std::erase_if(s.samples, [&](const Sample& p)
                    { const auto b = pocketed.find(p.ball); return p.time > 8.0 || (b != pocketed.end() && p.time >= b->second); });
                // A ball's track ends at its first jump faster than any shot:
                // from there it follows another ball.
                std::map<int, std::pair<double, cv::Point2d>> previous;
                std::map<int, double> broken;
                for (const auto& p : s.samples)
                {
                    if (broken.count(p.ball))
                        continue;
                    if (const auto it = previous.find(p.ball); it != previous.end() && p.time > it->second.first &&
                        cv::norm(p.position - it->second.second) / (p.time - it->second.first) > 7.0 * s.table.height)
                        broken[p.ball] = p.time;
                    previous[p.ball] = {p.time, p.position};
                }
                std::erase_if(s.samples, [&](const Sample& p)
                    { const auto b = broken.find(p.ball); return b != broken.end() && p.time >= b->second; });
                // A break scatters the rack; the tracks of many touching,
                // moving balls are not reliable enough to fit to.
                int moving = 0;
                for (int b = 0; b < int(s.rest.size()); ++b)
                    if (std::any_of(s.samples.begin(), s.samples.end(), [&](const Sample& p)
                        { return p.ball == b && cv::norm(p.position - s.rest[b]) > 2.0 * s.radius; }))
                        ++moving;
                if (moving > maxMoving)
                {
                    ++skipped["too many moving balls (break)"];
                    continue;
                }
                // The fit follows the cue ball until it reaches another ball.
                // Object-ball tracks can jump between balls (a ball nothing
                // touched shows a looping path), while the cue ball's white
                // disk is unmistakable; the other balls stay in the
                // simulation as obstacles at their rest spots.
                if (!withObjects)
                {
                    double contact = 1e9;
                    for (const auto& p : s.samples)
                        if (p.ball == s.cue)
                            for (int b = 0; b < int(s.rest.size()); ++b)
                                if (b != s.cue && cv::norm(p.position - s.rest[b]) < 2.3 * s.radius)
                                    contact = (std::min)(contact, p.time);
                    std::erase_if(s.samples, [&](const Sample& p) { return p.ball != s.cue || p.time >= contact; });
                }
                if (s.samples.size() < 20)
                {
                    ++skipped["too few samples"];
                    continue;
                }
                shots.push_back(std::move(s));
            }
        }
        for (const auto& [reason, count] : skipped)
            std::fprintf(stderr, "skipped %d: %s\n", count, reason.c_str());
        return shots;
    }

    // Per shot: launch velocity (x, y) in table heights/s and the time from
    // the hit to the first frame, in seconds.
    struct ShotCost
    {
        const Shot* shot;
        double until; // Only samples up to this time.

        bool operator()(double const* const* p, double* residuals) const
        {
            const auto params = BallPhysicsParams::from(p[0]);
            const double* rails = p[1];
            const double* launch = p[2];
            const auto table = tableFor(*shot, rails);
            BallSimulator sim(table, shot->table.height, params);
            std::vector<SimBall> balls;
            for (const auto& r : shot->rest)
                balls.push_back({r, {}, {}});
            const cv::Point2d v(launch[0] * shot->table.height, launch[1] * shot->table.height);
            balls[shot->cue].velocity = v;
            balls[shot->cue].spin = sim.cueSpin(v, shot->tip.value_or(cv::Point2f()));
            std::vector<double> times;
            for (const auto& s : shot->samples)
                times.push_back(s.time + launch[2]);
            std::vector<double> sorted = times;
            std::sort(sorted.begin(), sorted.end());
            sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
            std::vector<std::vector<cv::Point2d>> positions;
            sim.run(balls, sorted, positions);
            int k = 0;
            for (std::size_t i = 0; i < shot->samples.size(); ++i)
            {
                const auto& s = shot->samples[i];
                if (s.time > until)
                {
                    residuals[k++] = 0.0;
                    residuals[k++] = 0.0;
                    continue;
                }
                const auto index = std::lower_bound(sorted.begin(), sorted.end(), times[i]) - sorted.begin();
                auto at = positions[index][s.ball];
                if (!std::isfinite(at.x))
                    at = cv::Point2d(-1e4, -1e4); // Pocketed in the simulation but seen on the table.
                residuals[k++] = (at.x - s.position.x) / shot->radius;
                residuals[k++] = (at.y - s.position.y) / shot->radius;
            }
            return true;
        }
    };

    // Central differences with a fixed step for each parameter. Ceres' own
    // steps scale with the value and shrink to 1e-8 at zero, which moves a
    // rail line (stored in float) by nothing, so a parameter that starts at
    // zero would never move. These steps are small against the physics and
    // large against the rounding of the 1 ms simulation.
    class ShotCostFunction : public ceres::CostFunction
    {
    public:
        explicit ShotCostFunction(ShotCost cost) : cost_(cost)
        {
            set_num_residuals(int(2 * cost.shot->samples.size()));
            *mutable_parameter_block_sizes() = {BallPhysicsParams::count, 4, 3};
        }

        bool Evaluate(double const* const* parameters, double* residuals, double** jacobians) const override
        {
            if (!cost_(parameters, residuals))
                return false;
            if (!jacobians)
                return true;
            static const double paramSteps[BallPhysicsParams::count] =
                {0.01, 0.005, 0.05, 0.005, 0.005, 0.005, 0.005, 0.005, 0.002, 0.01, 0.01, 0.01};
            static const double railSteps[4] = {0.02, 0.02, 0.02, 0.02};      // Ball radii.
            static const double launchSteps[3] = {0.005, 0.005, 0.001};       // Table heights/s, s.
            const double* const steps[3] = {paramSteps, railSteps, launchSteps};
            const int sizes[3] = {BallPhysicsParams::count, 4, 3};
            const int n = num_residuals();
            std::vector<double> plus(n), minus(n);
            std::vector<std::vector<double>> copies(3);
            for (int b = 0; b < 3; ++b)
                copies[b].assign(parameters[b], parameters[b] + sizes[b]);
            for (int b = 0; b < 3; ++b)
            {
                if (!jacobians[b])
                    continue;
                for (int k = 0; k < sizes[b]; ++k)
                {
                    const double h = steps[b][k];
                    const double* blocks[3] = {copies[0].data(), copies[1].data(), copies[2].data()};
                    copies[b][k] = parameters[b][k] + h;
                    cost_(blocks, plus.data());
                    copies[b][k] = parameters[b][k] - h;
                    cost_(blocks, minus.data());
                    copies[b][k] = parameters[b][k];
                    for (int r = 0; r < n; ++r)
                        jacobians[b][r * sizes[b] + k] = (plus[r] - minus[r]) / (2.0 * h);
                }
            }
            return true;
        }

    private:
        ShotCost cost_;
    };

    struct Fit
    {
        std::vector<double> params;
        std::vector<double> rails{0, 0, 0, 0};
        // Launch speed from the power bar, table heights/s = a + b * power,
        // fitted to the training shots' launches.
        double speedAtZero = 0.0, speedPerPower = 0.0;
    };

    std::vector<double> initialLaunch(const Shot& s)
    {
        return {s.launchVelocity.x / s.table.height, s.launchVelocity.y / s.table.height, 0.008};
    }

    void addShot(ceres::Problem& problem, const Shot& shot, double until, double* params, double* rails, double* launch)
    {
        auto* cost = new ShotCostFunction(ShotCost{&shot, until});
        problem.AddResidualBlock(cost, new ceres::HuberLoss(1.0), params, rails, launch);
        problem.SetParameterLowerBound(launch, 2, 0.0);
        problem.SetParameterUpperBound(launch, 2, 0.05);
    }

    void bound(ceres::Problem& problem, double* params, double* rails)
    {
        const double low[BallPhysicsParams::count] = {0.05, 0.0, 0.0, 0.3, -0.5, 0.0, 0.0, 0.5, 0.0, -4.0, -4.0, 0.0};
        const double high[BallPhysicsParams::count] = {20.0, 3.0, 20.0, 1.0, 1.0, 1.5, 1.0, 1.0, 0.5, 4.0, 4.0, 5.0};
        for (int i = 0; i < BallPhysicsParams::count; ++i)
        {
            problem.SetParameterLowerBound(params, i, low[i]);
            problem.SetParameterUpperBound(params, i, high[i]);
        }
        for (int i = 0; i < 4; ++i)
        {
            problem.SetParameterLowerBound(rails, i, -1.0);
            problem.SetParameterUpperBound(rails, i, 1.0);
        }
    }

    Fit fitAll(const std::vector<const Shot*>& shots, const Fit& start)
    {
        Fit fit = start;
        std::vector<std::vector<double>> launches;
        for (const auto* s : shots)
            launches.push_back(initialLaunch(*s));
        ceres::Problem problem;
        for (std::size_t i = 0; i < shots.size(); ++i)
            addShot(problem, *shots[i], 1e9, fit.params.data(), fit.rails.data(), launches[i].data());
        bound(problem, fit.params.data(), fit.rails.data());
        ceres::Solver::Options options;
        options.max_num_iterations = 60;
        options.num_threads = 12;
        options.linear_solver_type = ceres::DENSE_SCHUR;
        options.minimizer_progress_to_stdout = false;
        ceres::Solver::Summary summary;
        ceres::Solve(options, &problem, &summary);
        std::fprintf(stderr, "  fit: %s, cost %.1f -> %.1f, %d iterations\n",
            summary.termination_type == ceres::CONVERGENCE ? "converged" : "stopped",
            summary.initial_cost, summary.final_cost, int(summary.iterations.size()));
        double n = 0, sp = 0, sv = 0, spp = 0, spv = 0;
        for (std::size_t i = 0; i < shots.size(); ++i)
            if (shots[i]->power >= 0.0)
            {
                const double p = shots[i]->power, v = std::hypot(launches[i][0], launches[i][1]);
                n += 1; sp += p; sv += v; spp += p * p; spv += p * v;
            }
        const double den = n * spp - sp * sp;
        if (n >= 2 && den > 1e-9)
        {
            fit.speedPerPower = (n * spv - sp * sv) / den;
            fit.speedAtZero = (sv - fit.speedPerPower * sp) / n;
        }
        else if (n >= 1)
            fit.speedAtZero = sv / n;
        return fit;
    }

    // Held-out: the first 0.15 s set the launch; the rest is predicted.
    struct Errors { std::vector<double> all, at1, at2, last; };

    // The cue ball's drawn path against the measured one, for this model and
    // for the live engine, by shot power: how far each measured center lies
    // from the path (up to the first ball contact) and how far the predicted
    // stop is from the measured one (shots that touch no ball).
    struct PathErrors { std::vector<double> path, engine, fromPower, stop, engineStop, stopFromPower; int engineNoStop = 0; };
    std::map<std::string, PathErrors> pathErrors;

    std::string powerBand(double power)
    {
        return power < 0.0 ? "power unknown" : power < 0.5 ? "power < 50%" : power < 0.8 ? "power 50-80%" : "power >= 80%";
    }

    double distanceToPath(cv::Point2d p, const std::vector<cv::Point2d>& path)
    {
        if (path.size() == 1)
            return cv::norm(p - path[0]);
        double best = 1e18;
        for (std::size_t i = 0; i + 1 < path.size(); ++i)
        {
            const cv::Point2d a = path[i], d = path[i + 1] - a;
            const double len = d.dot(d);
            const double t = len > 0.0 ? std::clamp((p - a).dot(d) / len, 0.0, 1.0) : 0.0;
            best = (std::min)(best, cv::norm(p - (a + d * t)));
        }
        return best;
    }

    // The live engine's cue path, as the overlay draws it, from a launch
    // direction, the charge and the dial, up to its first ball contact.
    std::vector<cv::Point2d> engineCuePath(const Shot& shot, cv::Point2d v, bool& stops)
    {
        const double R = shot.radius;
        const cv::Point2d start = shot.rest[shot.cue];
        const double zero[4] = {0, 0, 0, 0};
        const auto liveTable = tableFor(shot, zero);
        std::vector<DetectedBall> detected;
        for (int b = 0; b < int(shot.rest.size()); ++b)
            detected.push_back({cv::Point2f(shot.rest[b]), float(R), 1.0f, b == shot.cue});
        DetectedAim aim;
        const cv::Point2d dir = v * (1.0 / (std::max)(1e-9, cv::norm(v)));
        aim.start = cv::Point2f(start);
        aim.end = cv::Point2f(start + dir * (10.0 * R));
        aim.direction = cv::Point2f(dir);
        aim.confidence = 1.0f;
        aim.valid = true;
        PhysicsEngine engine;
        const auto result = engine.predict(liveTable, detected, aim,
            shot.power >= 0.0 ? std::optional<float>(float(shot.power)) : std::nullopt,
            PredictionScope::CueAndObject, nullptr, shot.tip ? shot.tip->x : 0.0f);
        std::vector<cv::Point2d> path;
        stops = false;
        for (const auto& seg : result.cuePath)
        {
            if (path.empty())
                path.push_back(cv::Point2d(seg.start));
            path.push_back(cv::Point2d(seg.end));
            if (seg.endType == CollisionType::Ball)
                break;
            if (seg.endType == CollisionType::Rest)
                stops = true;
        }
        return path;
    }

    void comparePaths(const Shot& shot, const std::vector<double>& params, const std::vector<double>& rails,
        const std::vector<double>& launch, const Fit& fit)
    {
        const double H = shot.table.height, R = shot.radius;
        const cv::Point2d v(launch[0] * H, launch[1] * H);
        const cv::Point2d start = shot.rest[shot.cue];
        // Measured: cue samples after the first 0.15 s, before the cue ball
        // comes within reach of another ball.
        double contact = 1e9;
        for (const auto& s : shot.samples)
            if (s.ball == shot.cue)
                for (int b = 0; b < int(shot.rest.size()); ++b)
                    if (b != shot.cue && cv::norm(s.position - shot.rest[b]) < 2.3 * R)
                        contact = (std::min)(contact, s.time);
        std::vector<cv::Point2d> measured;
        double lastTime = 0.0;
        for (const auto& s : shot.samples)
            if (s.ball == shot.cue && s.time > 0.15 && s.time < contact)
            {
                measured.push_back(s.position);
                lastTime = s.time;
            }
        if (measured.size() < 5)
            return;
        const bool stopped = contact > 1e8 && shot.endRest && lastTime >= shot.cueEnd - 1e-6;

        // This model: the cue ball's path up to its first ball contact.
        const auto table = tableFor(shot, rails.data());
        auto simulate = [&](cv::Point2d velocity)
        {
            BallSimulator sim(table, H, BallPhysicsParams::from(params.data()));
            std::vector<SimBall> balls;
            for (const auto& r : shot.rest)
                balls.push_back({r, {}, {}});
            balls[shot.cue].velocity = velocity;
            balls[shot.cue].spin = sim.cueSpin(velocity, shot.tip.value_or(cv::Point2f()));
            std::vector<double> times;
            for (double t = launch[2]; t < 15.0; t += 0.004)
                times.push_back(t);
            std::vector<std::vector<cv::Point2d>> positions;
            std::vector<SimEvent> events;
            sim.run(balls, times, positions, &events);
            double simContact = 1e9;
            for (const auto& e : events)
                if (e.kind == SimEvent::Kind::Ball && (e.ball == shot.cue || e.other == shot.cue))
                    simContact = (std::min)(simContact, e.time);
            std::vector<cv::Point2d> out;
            for (std::size_t k = 0; k < times.size() && times[k] <= simContact; ++k)
                if (std::isfinite(positions[k][shot.cue].x))
                    out.push_back(positions[k][shot.cue]);
            return out;
        };
        const auto path = simulate(v);
        // As the overlay would: the speed from the power bar alone.
        std::vector<cv::Point2d> powerPath;
        if (shot.power >= 0.0)
        {
            const double speed = (fit.speedAtZero + fit.speedPerPower * shot.power) * H;
            powerPath = simulate(v * (speed / (std::max)(1e-9, cv::norm(v))));
        }

        bool engineStops = false;
        const auto enginePath = engineCuePath(shot, v, engineStops);
        if (path.empty() || enginePath.size() < 2)
            return;

        auto& e = pathErrors[powerBand(shot.power)];
        for (const auto& m : measured)
        {
            e.path.push_back(distanceToPath(m, path) / R);
            e.engine.push_back(distanceToPath(m, enginePath) / R);
            if (!powerPath.empty())
                e.fromPower.push_back(distanceToPath(m, powerPath) / R);
        }
        if (stopped)
        {
            e.stop.push_back(cv::norm(path.back() - measured.back()) / R);
            if (!powerPath.empty())
                e.stopFromPower.push_back(cv::norm(powerPath.back() - measured.back()) / R);
            if (engineStops)
                e.engineStop.push_back(cv::norm(enginePath.back() - measured.back()) / R);
            else
                ++e.engineNoStop;
        }
    }

    void predict(const Shot& shot, const Fit& fit, Errors& errors, bool print)
    {
        auto launch = initialLaunch(shot);
        auto params = fit.params;
        auto rails = fit.rails;
        ceres::Problem problem;
        addShot(problem, shot, 0.15, params.data(), rails.data(), launch.data());
        problem.SetParameterBlockConstant(params.data());
        problem.SetParameterBlockConstant(rails.data());
        ceres::Solver::Options options;
        options.max_num_iterations = 30;
        ceres::Solver::Summary summary;
        ceres::Solve(options, &problem, &summary);

        std::vector<double> residuals(2 * shot.samples.size());
        const double* blocks[3] = {params.data(), rails.data(), launch.data()};
        ShotCost{&shot, 1e9}(blocks, residuals.data());
        std::map<int, std::pair<double, double>> lastByBall; // time, error
        // Only balls that moved: a ball that stays put is trivially right.
        std::vector<bool> moved(shot.rest.size(), false);
        for (const auto& s : shot.samples)
            if (cv::norm(s.position - shot.rest[s.ball]) > shot.radius)
                moved[s.ball] = true;
        for (std::size_t i = 0; i < shot.samples.size(); ++i)
        {
            const auto& s = shot.samples[i];
            if (s.time <= 0.15 || !moved[s.ball])
                continue;
            const double e = std::hypot(residuals[2 * i], residuals[2 * i + 1]);
            errors.all.push_back(e);
            if (std::abs(s.time - 1.0) < 0.02)
                errors.at1.push_back(e);
            if (std::abs(s.time - 2.0) < 0.02)
                errors.at2.push_back(e);
            auto& last = lastByBall[s.ball];
            if (s.time >= last.first)
                last = {s.time, e};
        }
        for (const auto& [ball, last] : lastByBall)
            errors.last.push_back(last.second);
        comparePaths(shot, params, rails, launch, fit);
        if (print)
            std::printf("shot,%s,%d,power=%.2f,tip=%.2f/%.2f,samples=%zu,last_error_r=%.2f\n", shot.recording.c_str(), shot.id,
                shot.power, shot.tip ? shot.tip->x : 0.0f, shot.tip ? shot.tip->y : 0.0f, shot.samples.size(),
                lastByBall.empty() ? 0.0 : lastByBall.begin()->second.second);
    }

    void summarize(const char* label, std::vector<double> v)
    {
        if (v.empty())
        {
            std::printf("  %-34s n=0\n", label);
            return;
        }
        std::sort(v.begin(), v.end());
        auto q = [&](double f) { return v[std::min(v.size() - 1, std::size_t(f * v.size()))]; };
        std::printf("  %-34s n=%5zu  median %6.2f  p90 %6.2f ball radii\n", label, v.size(), q(0.5), q(0.9));
    }
}

int main(int argc, char** argv)
{
    std::vector<std::string> files;
    bool allSpin = false;
    int maxMoving = 4;
    std::string drawDir;
    bool withObjects = false;
    bool drawDefaults = false;
    std::string engineDir;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--all-spin")
            allSpin = true;
        else if (a == "--max-moving" && i + 1 < argc)
            maxMoving = std::atoi(argv[++i]);
        else if (a == "--engine-report" && i + 1 < argc)
            engineDir = argv[++i];
        else if (a == "--draw-defaults")
            drawDefaults = true;
        else if (a == "--with-objects")
            withObjects = true;
        else if (a == "--draw" && i + 1 < argc)
            drawDir = argv[++i];
        else
            files.push_back(a);
    }
    if (files.empty())
    {
        std::cerr << "usage: fit_ball_physics <tracks.csv>... [--all-spin]\n";
        return 2;
    }
    const auto shots = load(files, allSpin, maxMoving, withObjects);
    if (!engineDir.empty())
    {
        // Where the live engine's drawn cue path leaves the measured one:
        // errors by power and by the leg the ball is on (rails passed so
        // far), whether the measured ball is past the end of the drawn path,
        // and pictures of the worst shots (white measured, red engine).
        Fit f;
        const auto defaults = BallPhysicsParams{}.values();
        f.params.assign(defaults.begin(), defaults.end());
        // sameLeg: the distance to the drawn leg with the same number of
        // rails passed (the last drawn leg when the drawing ended sooner), so
        // a point is not credited for lying near a later, unrelated leg.
        struct Cell { std::vector<double> errors, sameLeg; int beyond = 0; };
        std::map<std::string, std::map<int, Cell>> cells;
        struct Ranked { const Shot* shot; double worst; };
        std::vector<Ranked> ranked;
        for (const auto& shot : shots)
        {
            auto launch = initialLaunch(shot);
            auto params = f.params;
            auto rails = f.rails;
            {
                ceres::Problem problem;
                addShot(problem, shot, 0.15, params.data(), rails.data(), launch.data());
                problem.SetParameterBlockConstant(params.data());
                problem.SetParameterBlockConstant(rails.data());
                ceres::Solver::Options options;
                options.max_num_iterations = 30;
                ceres::Solver::Summary summary;
                ceres::Solve(options, &problem, &summary);
            }
            const double R = shot.radius, H = shot.table.height;
            bool stops = false;
            const auto path = engineCuePath(shot, {launch[0] * H, launch[1] * H}, stops);
            if (path.size() < 2)
                continue;
            const double zero[4] = {0, 0, 0, 0};
            const auto table = tableFor(shot, zero);
            double contact = 1e9;
            for (const auto& s : shot.samples)
                for (int b = 0; b < int(shot.rest.size()); ++b)
                    if (s.ball == shot.cue && b != shot.cue && cv::norm(s.position - shot.rest[b]) < 2.3 * R)
                        contact = (std::min)(contact, s.time);
            int legs = 0;
            bool inZone = false;
            double worst = 0.0;
            for (const auto& s : shot.samples)
            {
                if (s.ball != shot.cue || s.time >= contact)
                    continue;
                // A rail passed: the center comes within a radius of a cushion line.
                double nearest = 1e18;
                for (const auto& c : table.cushions)
                {
                    const cv::Point2d a(c.start), d = cv::Point2d(c.end) - a;
                    const double t = std::clamp((s.position - a).dot(d) / d.dot(d), 0.0, 1.0);
                    nearest = (std::min)(nearest, cv::norm(s.position - (a + d * t)));
                }
                const bool zone = nearest < R;
                if (zone && !inZone)
                    ++legs;
                inZone = zone;
                if (s.time <= 0.15)
                    continue;
                const double e = distanceToPath(s.position, path) / R;
                auto& cell = cells[powerBand(shot.power)][(std::min)(legs, 4)];
                cell.errors.push_back(e);
                const std::size_t segment = (std::min)(std::size_t(legs), path.size() - 2);
                cell.sameLeg.push_back(distanceToPath(s.position, {path[segment], path[segment + 1]}) / R);
                // Past the drawn end: nearer to the end point than to any
                // earlier part of the path, and beyond it along the last leg.
                const cv::Point2d last = path.back(), before = path[path.size() - 2];
                if ((s.position - last).dot(last - before) > 0.0 && e > 1.0)
                    ++cell.beyond;
                worst = (std::max)(worst, e);
            }
            ranked.push_back({&shot, worst});
            if (std::getenv("PLATO_SHOT_ENDS"))
            {
                // Drawn length and the measured length up to the first ball
                // contact (or the last sample), table heights.
                double drawn = 0.0, measured = 0.0;
                for (size_t i = 1; i < path.size(); ++i)
                    drawn += cv::norm(path[i] - path[i - 1]);
                cv::Point2d previous = shot.rest[shot.cue];
                for (const auto& s : shot.samples)
                    if (s.ball == shot.cue && s.time < contact)
                    {
                        measured += cv::norm(s.position - previous);
                        previous = s.position;
                    }
                std::fprintf(stderr, "end,%s,%d,%.2f,%s,%s,drawn %.2f H,measured %.2f H,worst %.1f r\n",
                    shot.recording.c_str(), shot.id, shot.power, stops ? "engine stops" : "engine open",
                    shot.endRest && contact > 1e8 ? "ball stopped" : "ball moving", drawn / H, measured / H, worst);
            }
        }
        std::printf("live engine cue path error by leg (rails passed), ball radii; 'past end' = the ball went beyond the drawn path\n");
        for (auto& [band, legs] : cells)
        {
            std::printf(" %s\n", band.c_str());
            for (auto& [leg, cell] : legs)
            {
                auto& v = cell.errors;
                std::sort(v.begin(), v.end());
                auto& w = cell.sameLeg;
                std::sort(w.begin(), w.end());
                std::printf("   leg %d%s  n=%5zu  median %6.2f  p90 %6.2f  past end %d   same leg: median %6.2f  p90 %6.2f\n",
                    leg, leg == 4 ? "+" : " ", v.size(), v[v.size() / 2], v[(std::min)(v.size() - 1, v.size() * 9 / 10)],
                    cell.beyond, w[w.size() / 2], w[(std::min)(w.size() - 1, w.size() * 9 / 10)]);
            }
        }
        // Path length: the engine ends the drawn path where the power says
        // the ball stops. Against the measured travel of the cue ball: shots
        // where it stopped on the table without touching a ball, and shots
        // where it was still moving when the engine's path had already ended.
        {
            std::printf("\ndrawn path length against the measured travel (engine/measured):\n");
            std::vector<double> stoppedRatio, shortRatio;
            int stopsCount = 0, tooShort = 0;
            for (const auto& shot : shots)
            {
                if (shot.power < 0.0)
                    continue;
                auto launch = initialLaunch(shot);
                const double H = shot.table.height, R = shot.radius;
                bool stops = false;
                const auto path = engineCuePath(shot, {launch[0] * H, launch[1] * H}, stops);
                if (!stops || path.size() < 2)
                    continue;
                ++stopsCount;
                double engineLength = 0.0;
                for (std::size_t i = 1; i < path.size(); ++i)
                    engineLength += cv::norm(path[i] - path[i - 1]);
                double contact = 1e9;
                for (const auto& s : shot.samples)
                    for (int b = 0; b < int(shot.rest.size()); ++b)
                        if (s.ball == shot.cue && b != shot.cue && cv::norm(s.position - shot.rest[b]) < 2.3 * R)
                            contact = (std::min)(contact, s.time);
                double measuredLength = 0.0, lastTime = 0.0;
                cv::Point2d previous = shot.rest[shot.cue];
                for (const auto& s : shot.samples)
                    if (s.ball == shot.cue && s.time < contact)
                    {
                        measuredLength += cv::norm(s.position - previous);
                        previous = s.position;
                        lastTime = s.time;
                    }
                const bool stopped = contact > 1e8 && shot.endRest && lastTime >= shot.cueEnd - 1e-6;
                if (stopped)
                    stoppedRatio.push_back(engineLength / measuredLength);
                else if (measuredLength > engineLength)
                {
                    ++tooShort;
                    shortRatio.push_back(engineLength / measuredLength);
                }
                std::printf("  length,%s,%d,%.2f,%s,engine %.2f H,measured %.2f H%s\n", shot.recording.c_str(), shot.id, shot.power,
                    stopped ? "stopped" : "moving", engineLength / H, measuredLength / H, !stopped && measuredLength > engineLength ? " (engine ended first)" : "");
            }
            auto med = [](std::vector<double> v) { if (v.empty()) return 0.0; std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
            std::printf("  engine paths ending in a stop: %d; measured ball still moving past that end: %d (median length ratio %.2f)\n",
                stopsCount, tooShort, med(shortRatio));
            std::printf("  measured stops: %zu (median engine/measured length %.2f)\n", stoppedRatio.size(), med(stoppedRatio));
        }

        // Each rebound on its own: the engine's rebound law fed the measured
        // incoming direction, rail after rail in the shot's order, against
        // the measured outgoing direction. Positive error: the ball left the
        // rail more along it (wider) than the law says.
        struct Rebound { int index; float spin; double engine, mirror; bool widens; double speed; std::string recording;
            int shot; float tipY; double power; cv::Point2f normal; double angleIn, slopeMeasured, slopeEngine, slopeNoSpin, slopeMirror; };
        std::vector<Rebound> rebounds;
        for (const auto& shot : shots)
        {
            const double R = shot.radius;
            const double zero[4] = {0, 0, 0, 0};
            const auto table = tableFor(shot, zero);
            std::vector<const Sample*> cue;
            for (const auto& s : shot.samples)
                if (s.ball == shot.cue)
                    cue.push_back(&s);
            // Runs of samples away from the rails are legs; the rail between
            // two legs is the cushion nearest the samples in between.
            struct Leg { std::vector<const Sample*> samples; };
            std::vector<Leg> legs(1);
            std::vector<cv::Point2f> normals;
            bool inZone = false;
            for (const auto* s : cue)
            {
                double nearest = 1e18;
                cv::Point2f normal;
                for (const auto& c : table.cushions)
                {
                    const cv::Point2d a(c.start), d = cv::Point2d(c.end) - a;
                    const double t = std::clamp((s->position - a).dot(d) / d.dot(d), 0.0, 1.0);
                    const double dist = cv::norm(s->position - (a + d * t));
                    if (dist < nearest)
                    {
                        nearest = dist;
                        normal = c.normal;
                    }
                }
                const bool zone = nearest < 1.5 * R;
                if (zone && !inZone)
                {
                    normals.push_back(normal);
                    legs.emplace_back();
                }
                inZone = zone;
                if (!zone)
                    legs.back().samples.push_back(s);
            }
            ReboundCalibration::ReboundState state;
            const cv::Point2f firstNormal = normals.empty() ? cv::Point2f() : normals.front();
            for (std::size_t k = 0; k < normals.size() && k + 1 < legs.size(); ++k)
            {
                const auto& in = legs[k].samples;
                const auto& out = legs[k + 1].samples;
                if (in.size() < 3 || out.size() < 3)
                    break;
                const auto inA = in[in.size() - (std::min)(in.size(), std::size_t(6))]->position, inB = in.back()->position;
                const auto outA = out.front()->position, outB = out[(std::min)(out.size(), std::size_t(6)) - 1]->position;
                if (cv::norm(inB - inA) < 3.0 * R || cv::norm(outB - outA) < 3.0 * R)
                    break;
                const cv::Point2f n = normals[k];
                const cv::Point2f dirIn = cv::Point2f((inB - inA) * (1.0 / cv::norm(inB - inA)));
                const cv::Point2f dirOut = cv::Point2f((outB - outA) * (1.0 / cv::norm(outB - outA)));
                if (dirIn.dot(n) >= 0.0f || dirOut.dot(n) <= 0.0f)
                    break; // Not a rebound from this rail.
                const cv::Point2f mirror = dirIn - n * (2.0f * dirIn.dot(n));
                const float spin = shot.tip ? shot.tip->x : 0.0f;
                auto engineOut = ReboundCalibration::adjustDirection(mirror, n, int(k), &firstNormal,
                    shot.power >= 0.0 ? std::optional<float>(float(shot.power)) : std::nullopt, state);
                const cv::Point2f noSpin = engineOut;
                engineOut = ReboundCalibration::applySideSpin(engineOut, n, spin, int(k));
                const cv::Point2f t(n.y, -n.x);
                const double sign = mirror.dot(t) >= 0.0f ? 1.0 : -1.0;
                auto angle = [&](cv::Point2f d) { return std::atan2(double(d.dot(t)), double(d.dot(n))) * 180.0 / CV_PI; };
                const double speed = cv::norm(inB - inA) / (in.back()->time - in[in.size() - (std::min)(in.size(), std::size_t(6))]->time) / shot.table.height;
                // Tangent over normal component of an outgoing direction, in the
                // rail's own tangent (n.y, -n.x): applySideSpin adds gain * spin to it.
                auto slope = [&](cv::Point2f d) { return double(d.dot(t)) / (std::max)(1e-6, double(d.dot(n))); };
                rebounds.push_back({int(k), spin, sign * (angle(dirOut) - angle(engineOut)), sign * (angle(dirOut) - angle(mirror)),
                    engineOut.dot(t) * spin * engineOut.dot(n) > 0.0f, speed, shot.recording,
                    shot.id, shot.tip ? shot.tip->y : 0.0f, shot.power, n,
                    std::abs(std::atan2(double(dirIn.dot(t)), double(-dirIn.dot(n)))) * 180.0 / CV_PI,
                    slope(dirOut), slope(engineOut), slope(noSpin), slope(mirror)});
            }
        }
        std::printf("\nrebound law alone, measured incoming direction, degrees (positive: the ball left wider than predicted)\n");
        for (int k = 0; k < 4; ++k)
            for (const char* group : {"left", "center", "right"})
            {
                std::vector<double> e, a, m;
                for (const auto& r : rebounds)
                {
                    const char* g = r.spin < -0.3f ? "left" : r.spin > 0.3f ? "right" : "center";
                    if ((std::min)(r.index, 3) == k && std::string(g) == group)
                    {
                        e.push_back(r.engine);
                        a.push_back(std::abs(r.engine));
                        m.push_back(std::abs(r.mirror));
                    }
                }
                if (e.empty())
                    continue;
                std::sort(e.begin(), e.end());
                auto mean = [](const std::vector<double>& v) { double s = 0; for (double x : v) s += x; return s / v.size(); };
                std::printf("  rail %d%s %-6s n=%3zu  mean %6.2f  median %6.2f  mean |error| %5.2f  (plain mirror %5.2f)\n",
                    k + 1, k == 3 ? "+" : " ", group, e.size(), mean(e), e[e.size() / 2], mean(a), mean(m));
            }
        {
            std::FILE* out = std::fopen((engineDir + "/rebounds.csv").c_str(), "w");
            std::fprintf(out, "recording,index,spin,widens,speed,engine_error_deg,mirror_error_deg,shot,tip_y,power,"
                "normal_x,normal_y,angle_in,slope_measured,slope_engine,slope_no_spin,slope_mirror\n");
            for (const auto& r : rebounds)
                std::fprintf(out, "%s,%d,%.3f,%d,%.3f,%.3f,%.3f,%d,%.3f,%.3f,%.0f,%.0f,%.3f,%.5f,%.5f,%.5f,%.5f\n",
                    r.recording.c_str(), r.index, r.spin, r.widens ? 1 : 0, r.speed, r.engine, r.mirror,
                    r.shot, r.tipY, r.power, r.normal.x, r.normal.y, r.angleIn,
                    r.slopeMeasured, r.slopeEngine, r.slopeNoSpin, r.slopeMirror);
            std::fclose(out);
        }

        std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) { return a.worst > b.worst; });
        for (std::size_t k = 0; k < ranked.size() && k < 10; ++k)
        {
            const auto& shot = *ranked[k].shot;
            std::printf("worst %zu: %s shot %d power %.2f tip %.2f max error %.1f r\n", k, shot.recording.c_str(), shot.id,
                shot.power, shot.tip ? shot.tip->x : 0.0f, ranked[k].worst);
            auto launch = initialLaunch(shot);
            bool stops = false;
            const double H = shot.table.height;
            const auto path = engineCuePath(shot, {launch[0] * H, launch[1] * H}, stops);
            const double scale = 0.6;
            const cv::Point2d origin(shot.table.x - 20, shot.table.y - 20);
            auto px = [&](cv::Point2d p) { return cv::Point(cvRound((p.x - origin.x) * scale), cvRound((p.y - origin.y) * scale)); };
            cv::Mat img(cvRound((shot.table.height + 40) * scale), cvRound((shot.table.width + 40) * scale), CV_8UC3, cv::Scalar(40, 90, 40));
            const double zero[4] = {0, 0, 0, 0};
            for (const auto& c : tableFor(shot, zero).cushions)
                cv::line(img, px(cv::Point2d(c.start)), px(cv::Point2d(c.end)), {200, 120, 60}, 1, cv::LINE_AA);
            for (int b = 0; b < int(shot.rest.size()); ++b)
                cv::circle(img, px(shot.rest[b]), cvRound(shot.radius * scale), b == shot.cue ? cv::Scalar(255, 255, 255) : cv::Scalar(0, 200, 0), 1, cv::LINE_AA);
            for (std::size_t i = 1; i < path.size(); ++i)
                cv::line(img, px(path[i - 1]), px(path[i]), {60, 60, 255}, 1, cv::LINE_AA);
            for (const auto& s : shot.samples)
                if (s.ball == shot.cue)
                    cv::circle(img, px(s.position), 2, {255, 255, 255}, cv::FILLED);
            char text[256];
            std::snprintf(text, sizeof(text), "shot %d power %.2f tip %.2f/%.2f", shot.id, shot.power,
                shot.tip ? shot.tip->x : 0.0f, shot.tip ? shot.tip->y : 0.0f);
            cv::putText(img, text, {5, 14}, cv::FONT_HERSHEY_SIMPLEX, 0.4, {255, 255, 255}, 1, cv::LINE_AA);
            cv::imwrite(engineDir + "/worst_" + std::to_string(k) + ".png", img);
        }
        return 0;
    }
    if (!drawDir.empty())
    {
        // Measured against simulated paths with the parameters fitted to all
        // shots (the defaults with --draw-defaults), the launch set from the
        // first 0.15 s: white/gray the cue ball, green and yellow the other
        // balls, measured then simulated.
        Fit f;
        const auto defaults = BallPhysicsParams{}.values();
        f.params.assign(defaults.begin(), defaults.end());
        if (!drawDefaults)
        {
            std::vector<const Shot*> all;
            for (const auto& s : shots)
                all.push_back(&s);
            f = fitAll(all, f);
        }
        for (const auto& shot : shots)
        {
            auto launch = initialLaunch(shot);
            auto params = f.params;
            auto rails = f.rails;
            {
                ceres::Problem problem;
                addShot(problem, shot, 0.15, params.data(), rails.data(), launch.data());
                problem.SetParameterBlockConstant(params.data());
                problem.SetParameterBlockConstant(rails.data());
                ceres::Solver::Options options;
                options.max_num_iterations = 30;
                ceres::Solver::Summary summary;
                ceres::Solve(options, &problem, &summary);
            }
            const auto table = tableFor(shot, rails.data());
            BallSimulator sim(table, shot.table.height, BallPhysicsParams::from(params.data()));
            std::vector<SimBall> balls;
            for (const auto& r : shot.rest)
                balls.push_back({r, {}, {}});
            const cv::Point2d v(launch[0] * shot.table.height, launch[1] * shot.table.height);
            balls[shot.cue].velocity = v;
            balls[shot.cue].spin = sim.cueSpin(v, shot.tip.value_or(cv::Point2f()));
            double end = 0.0;
            for (const auto& s : shot.samples)
                end = (std::max)(end, s.time);
            std::vector<double> times;
            for (double t = launch[2]; t <= end + launch[2]; t += 0.004)
                times.push_back(t);
            std::vector<std::vector<cv::Point2d>> positions;
            std::vector<SimEvent> events;
            sim.run(balls, times, positions, &events);
            const auto init = initialLaunch(shot);
            std::fprintf(stderr, "shot %d init v=(%.3f,%.3f) fitted v=(%.3f,%.3f) t0=%.4f; events:", shot.id,
                init[0], init[1], launch[0], launch[1], launch[2]);
            for (std::size_t k = 0; k < events.size() && k < 6; ++k)
                std::fprintf(stderr, " %s@%.3f(%d,%d)", events[k].kind == SimEvent::Kind::Rail ? "rail" :
                    events[k].kind == SimEvent::Kind::Ball ? "ball" : "pocket", events[k].time, events[k].ball, events[k].other);
            std::fprintf(stderr, "\n");

            const double scale = 0.6;
            const cv::Point2d origin(shot.table.x - 20, shot.table.y - 20);
            auto px = [&](cv::Point2d p) { return cv::Point(cvRound((p.x - origin.x) * scale), cvRound((p.y - origin.y) * scale)); };
            cv::Mat img(cvRound((shot.table.height + 40) * scale), cvRound((shot.table.width + 40) * scale), CV_8UC3, cv::Scalar(40, 90, 40));
            for (const auto& c : table.cushions)
                cv::line(img, px(cv::Point2d(c.start)), px(cv::Point2d(c.end)), {200, 120, 60}, 1, cv::LINE_AA);
            for (const auto& p : table.pockets)
                cv::circle(img, px(cv::Point2d(p.center)), cvRound(p.radius * scale), {0, 0, 0}, 1, cv::LINE_AA);
            for (int b = 0; b < int(shot.rest.size()); ++b)
            {
                const bool cue = b == shot.cue;
                cv::circle(img, px(shot.rest[b]), cvRound(shot.radius * scale), cue ? cv::Scalar(255, 255, 255) : cv::Scalar(0, 200, 0), 1, cv::LINE_AA);
                std::vector<cv::Point> sim, seen;
                for (const auto& row : positions)
                    if (std::isfinite(row[b].x))
                        sim.push_back(px(row[b]));
                for (const auto& s : shot.samples)
                    if (s.ball == b)
                        seen.push_back(px(s.position));
                for (std::size_t k = 1; k < sim.size(); ++k)
                    cv::line(img, sim[k - 1], sim[k], cue ? cv::Scalar(140, 140, 140) : cv::Scalar(0, 220, 255), 1, cv::LINE_AA);
                for (const auto& p : seen)
                    cv::circle(img, p, 2, cue ? cv::Scalar(255, 255, 255) : cv::Scalar(0, 255, 0), cv::FILLED);
            }
            char text[256];
            std::snprintf(text, sizeof(text), "shot %d power %.2f tip %.2f/%.2f v %.2f H/s", shot.id, shot.power,
                shot.tip ? shot.tip->x : 0.0f, shot.tip ? shot.tip->y : 0.0f, std::hypot(launch[0], launch[1]));
            cv::putText(img, text, {5, 14}, cv::FONT_HERSHEY_SIMPLEX, 0.4, {255, 255, 255}, 1, cv::LINE_AA);
            const auto stem = std::filesystem::path(shot.recording).stem().string();
            cv::imwrite(drawDir + "/" + stem + "_" + std::to_string(shot.id) + ".png", img);
        }
        return 0;
    }
    std::printf("%zu shots\n", shots.size());
    if (shots.empty())
        return 1;

    Fit start;
    const auto defaults = BallPhysicsParams{}.values();
    start.params.assign(defaults.begin(), defaults.end());
    std::vector<const Shot*> all;
    for (const auto& s : shots)
        all.push_back(&s);
    const auto full = fitAll(all, start);
    std::printf("fitted on all shots:\n");
    for (int i = 0; i < BallPhysicsParams::count; ++i)
        std::printf("  %-22s %.4f\n", BallPhysicsParams::name(i), full.params[i]);
    std::printf("  rail offsets (ball radii, into the table): left %.3f right %.3f top %.3f bottom %.3f\n",
        full.rails[0], full.rails[1], full.rails[2], full.rails[3]);
    std::printf("  launch speed (table heights/s) = %.3f + %.3f * power\n", full.speedAtZero, full.speedPerPower);
    for (const auto& s : shots)
        if (s.power >= 0.0)
            std::printf("  launch,%.3f,%.3f\n", s.power, std::hypot(s.launchVelocity.x, s.launchVelocity.y) / s.table.height);

    // Leave one recording out.
    std::vector<std::string> recordings;
    for (const auto& s : shots)
        if (std::find(recordings.begin(), recordings.end(), s.recording) == recordings.end())
            recordings.push_back(s.recording);
    Errors held;
    if (recordings.size() >= 2)
        for (const auto& r : recordings)
        {
            std::vector<const Shot*> train;
            for (const auto& s : shots)
                if (s.recording != r)
                    train.push_back(&s);
            std::fprintf(stderr, "held out %s:\n", r.c_str());
            const auto fit = fitAll(train, full);
            for (const auto& s : shots)
                if (s.recording == r)
                    predict(s, fit, held, true);
        }
    std::printf("\nheld-out recordings, predicted after the first 0.15 s:\n");
    summarize("every measured position", held.all);
    summarize("1 s after the hit", held.at1);
    summarize("2 s after the hit", held.at2);
    summarize("last measured position of each ball", held.last);

    std::printf("\ncue ball path, held-out, distance of measured centers from the drawn path (ball radii):\n");
    for (const auto& [band, e] : pathErrors)
    {
        std::printf(" %s\n", band.c_str());
        summarize("  fitted physics: path", e.path);
        summarize("  live engine:    path", e.engine);
        summarize("  fitted, speed from power: path", e.fromPower);
        summarize("  fitted physics: stop point", e.stop);
        summarize("  live engine:    stop point", e.engineStop);
        summarize("  fitted, speed from power: stop", e.stopFromPower);
        if (e.engineNoStop)
            std::printf("    live engine drew no stop on %d of those shots\n", e.engineNoStop);
    }
    return 0;
}
