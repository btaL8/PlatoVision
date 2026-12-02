#include "BallPhysics.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    constexpr double inertia = 0.4; // Solid sphere, I = 2/5 m R^2.

    cv::Vec3d cross(const cv::Vec3d& a, const cv::Vec3d& b)
    {
        return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }

    cv::Vec3d flat(cv::Point2d v) { return {v.x, v.y, 0.0}; }

    double length(cv::Point2d v) { return std::sqrt(v.dot(v)); }
}

std::array<double, BallPhysicsParams::count> BallPhysicsParams::values() const
{
    return {slide, roll, spinDecay, railRestitution, railRestitutionDrop, railFriction, railGrip,
        ballRestitution, ballFriction, sideTipScale, verticalTipScale, damping};
}

BallPhysicsParams BallPhysicsParams::from(const double* v)
{
    BallPhysicsParams p;
    p.slide = v[0]; p.roll = v[1]; p.spinDecay = v[2];
    p.railRestitution = v[3]; p.railRestitutionDrop = v[4]; p.railFriction = v[5]; p.railGrip = v[6];
    p.ballRestitution = v[7]; p.ballFriction = v[8]; p.sideTipScale = v[9]; p.verticalTipScale = v[10];
    p.damping = v[11];
    return p;
}

const char* BallPhysicsParams::name(int index)
{
    static const char* names[count] = {"slide", "roll", "spin_decay", "rail_restitution",
        "rail_restitution_drop", "rail_friction", "rail_grip", "ball_restitution", "ball_friction",
        "side_tip_scale", "vertical_tip_scale", "damping"};
    return index >= 0 && index < count ? names[index] : "?";
}

BallSimulator::BallSimulator(const TableModel& table, double tableHeight, const BallPhysicsParams& params)
    : table_(table), height_(tableHeight), radius_(table.ballRadius), params_(params)
{
}

cv::Vec3d BallSimulator::cueSpin(cv::Point2d velocity, cv::Point2f tip) const
{
    // A cue hit b radii off center gives an angular speed of 2.5 b v / R.
    const double speed = length(velocity);
    if (speed <= 0.0)
        return {};
    const cv::Point2d d = velocity * (1.0 / speed);
    // Follow turns the ball the way it rolls: the rolling axis for d is
    // (dy, -dx, 0) in this frame. Side spin turns it about the vertical.
    const double follow = 2.5 * params_.verticalTipScale * tip.y * speed / radius_;
    const double side = 2.5 * params_.sideTipScale * tip.x * speed / radius_;
    return {follow * d.y, -follow * d.x, side};
}

bool BallSimulator::moving(const SimBall& ball) const
{
    return ball.onTable && (length(ball.velocity) > 1e-3 * height_ ||
        std::abs(ball.spin[2]) * radius_ > 1e-3 * height_);
}

void BallSimulator::advance(std::vector<SimBall>& balls, double dt)
{
    const double R = radius_;
    const double slide = params_.slide * height_, roll = params_.roll * height_;
    const double spinDecay = params_.spinDecay * height_ / R;
    for (auto& b : balls)
    {
        if (!b.onTable)
            continue;
        // Slip of the cloth contact point: v + w x (0, 0, R).
        const cv::Point2d slip(b.velocity.x + b.spin[1] * R, b.velocity.y - b.spin[0] * R);
        const double slipSpeed = length(slip);
        const cv::Point2d start = b.velocity;
        double t = dt;
        if (slipSpeed > 1e-9)
        {
            // Sliding: friction opposes the slip, which shrinks at 3.5 times
            // the deceleration; the ball rolls once it reaches zero.
            const cv::Point2d u = slip * (1.0 / slipSpeed);
            const double slideTime = (std::min)(dt, slipSpeed / (3.5 * slide));
            b.velocity -= u * (slide * slideTime);
            b.spin[0] += 2.5 * slide * u.y / R * slideTime;
            b.spin[1] -= 2.5 * slide * u.x / R * slideTime;
            b.position += (start + b.velocity) * (0.5 * slideTime);
            t -= slideTime;
        }
        if (t > 0.0)
        {
            // Rolling: the spin follows the velocity.
            const double speed = length(b.velocity);
            if (speed > 0.0)
            {
                const double after = (std::max)(0.0, speed - roll * t);
                const double moving = speed > roll * t ? t : speed / roll;
                const cv::Point2d before = b.velocity;
                b.velocity *= after / speed;
                b.position += (before + b.velocity) * (0.5 * moving);
            }
            b.spin[0] = b.velocity.y / R;
            b.spin[1] = -b.velocity.x / R;
        }
        if (params_.damping > 0.0)
        {
            // Slowing in proportion to speed keeps the slip: velocity and
            // rolling spin shrink together.
            const double keep = std::exp(-params_.damping * dt);
            const cv::Point2d before = b.velocity;
            b.velocity *= keep;
            b.position -= before * ((1.0 - keep) * 0.5 * dt);
            b.spin[0] *= keep;
            b.spin[1] *= keep;
        }
        const double z = std::abs(b.spin[2]);
        b.spin[2] = z > spinDecay * dt ? b.spin[2] - std::copysign(spinDecay * dt, b.spin[2]) : 0.0;
    }
}

void BallSimulator::railImpulse(SimBall& b, cv::Point2d normal) const
{
    const double approach = -b.velocity.dot(normal);
    if (approach <= 0.0)
        return;
    const double e = std::clamp(params_.railRestitution - params_.railRestitutionDrop * approach / height_, 0.0, 1.0);
    const double normalImpulse = (1.0 + e) * approach; // Per unit mass.
    // Contact point at the ball's equator on the rail side.
    const cv::Vec3d r = flat(normal) * -radius_;
    const cv::Vec3d n = flat(normal);
    const cv::Vec3d contactVelocity = flat(b.velocity) + cross(b.spin, r);
    const cv::Vec3d slip = contactVelocity - n * contactVelocity.dot(n);
    const double slipSpeed = std::sqrt(slip.dot(slip));
    cv::Vec3d impulse = n * normalImpulse;
    if (slipSpeed > 1e-9)
        impulse -= slip * ((std::min)(params_.railFriction * normalImpulse, params_.railGrip * slipSpeed) / slipSpeed);
    b.velocity += cv::Point2d(impulse[0], impulse[1]);
    b.spin += cross(r, impulse) * (1.0 / (inertia * radius_ * radius_));
}

void BallSimulator::ballImpulse(SimBall& a, SimBall& b) const
{
    cv::Point2d d = b.position - a.position;
    const double distance = length(d);
    if (distance <= 0.0)
        return;
    d *= 1.0 / distance;
    const double approach = (a.velocity - b.velocity).dot(d);
    if (approach <= 0.0)
        return;
    const double normalImpulse = 0.5 * (1.0 + params_.ballRestitution) * approach;
    const cv::Vec3d n = flat(d);
    const cv::Vec3d ra = n * radius_, rb = n * -radius_;
    const cv::Vec3d relative = flat(a.velocity) + cross(a.spin, ra) - flat(b.velocity) - cross(b.spin, rb);
    const cv::Vec3d slip = relative - n * relative.dot(n);
    const double slipSpeed = std::sqrt(slip.dot(slip));
    cv::Vec3d impulse = n * -normalImpulse; // On ball a.
    if (slipSpeed > 1e-9)
        impulse -= slip * ((std::min)(params_.ballFriction * normalImpulse, slipSpeed / 7.0) / slipSpeed);
    a.velocity += cv::Point2d(impulse[0], impulse[1]);
    b.velocity -= cv::Point2d(impulse[0], impulse[1]);
    const double scale = 1.0 / (inertia * radius_ * radius_);
    a.spin += cross(ra, impulse) * scale;
    b.spin += cross(rb, -impulse) * scale;
}

void BallSimulator::collide(std::vector<SimBall>& balls, double now, std::vector<SimEvent>* events)
{
    const double R = radius_;
    for (int i = 0; i < int(balls.size()); ++i)
    {
        auto& b = balls[i];
        if (!b.onTable)
            continue;
        for (const auto& pocket : table_.pockets)
            if (cv::norm(cv::Point2f(b.position) - pocket.center) < pocket.radius)
            {
                b.onTable = false;
                if (events)
                    events->push_back({SimEvent::Kind::Pocket, now, i, -1, b.position});
                break;
            }
        if (!b.onTable)
            continue;
        for (int s = 0; s < int(table_.cushions.size()); ++s)
        {
            const auto& c = table_.cushions[s];
            const cv::Point2d a(c.start), e(c.end), n(c.normal);
            const cv::Point2d along = e - a;
            const double span = along.dot(along);
            const double t = span > 0.0 ? (b.position - a).dot(along) / span : -1.0;
            if (t < 0.0 || t > 1.0)
                continue;
            // Cushion lines are where the ball's center sits at contact
            // (TableGeometry), as the live engine draws them.
            const double gap = (b.position - a).dot(n);
            if (gap >= 0.0 || b.velocity.dot(n) >= 0.0)
                continue;
            // Back to the moment of contact, rebound, and return to now.
            const double approach = -b.velocity.dot(n);
            const double back = (std::min)(-gap / approach, step);
            b.position -= b.velocity * back;
            railImpulse(b, n);
            b.position += b.velocity * back;
            if (events)
                events->push_back({SimEvent::Kind::Rail, now - back, i, s, b.position});
        }
    }
    for (int i = 0; i < int(balls.size()); ++i)
        for (int j = i + 1; j < int(balls.size()); ++j)
        {
            auto& a = balls[i];
            auto& b = balls[j];
            if (!a.onTable || !b.onTable)
                continue;
            const cv::Point2d d = b.position - a.position;
            const double distance = length(d);
            if (distance >= 2.0 * R)
                continue;
            const cv::Point2d relative = b.velocity - a.velocity;
            const double closing = -relative.dot(d);
            if (closing <= 0.0)
                continue;
            // Time since contact: |d - relative * back| = 2R.
            const double rr = relative.dot(relative);
            const double dr = d.dot(relative);
            const double disc = dr * dr - rr * (d.dot(d) - 4.0 * R * R);
            double back = rr > 0.0 && disc >= 0.0 ? (dr + std::sqrt(disc)) / rr : 0.0;
            back = std::clamp(back, 0.0, step);
            a.position -= a.velocity * back;
            b.position -= b.velocity * back;
            ballImpulse(a, b);
            a.position += a.velocity * back;
            b.position += b.velocity * back;
            if (events)
                events->push_back({SimEvent::Kind::Ball, now - back, i, j, a.position});
        }
}

void BallSimulator::run(std::vector<SimBall>& balls, const std::vector<double>& times,
    std::vector<std::vector<cv::Point2d>>& positions, std::vector<SimEvent>* events)
{
    positions.assign(times.size(), std::vector<cv::Point2d>(balls.size()));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    double now = 0.0;
    std::size_t next = 0;
    auto record = [&](std::size_t k)
    {
        for (std::size_t i = 0; i < balls.size(); ++i)
            positions[k][i] = balls[i].onTable ? balls[i].position : cv::Point2d(nan, nan);
    };
    while (next < times.size() && times[next] <= now)
        record(next++);
    while (next < times.size())
    {
        if (!std::any_of(balls.begin(), balls.end(), [&](const SimBall& b) { return moving(b); }))
        {
            while (next < times.size())
                record(next++);
            break;
        }
        const double dt = (std::min)(step, times[next] - now);
        advance(balls, dt);
        now += dt;
        collide(balls, now, events);
        while (next < times.size() && times[next] <= now + 1e-12)
            record(next++);
    }
}

double BallSimulator::runToRest(std::vector<SimBall>& balls, double maxSeconds, std::vector<SimEvent>* events)
{
    double now = 0.0;
    while (now < maxSeconds && std::any_of(balls.begin(), balls.end(), [&](const SimBall& b) { return moving(b); }))
    {
        advance(balls, step);
        now += step;
        collide(balls, now, events);
    }
    return now;
}
