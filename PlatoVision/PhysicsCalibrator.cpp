#define GLOG_USE_GLOG_EXPORT

#include "PhysicsCalibrator.h"

#pragma warning(push)
#pragma warning(disable : 4996)

#include <ceres/ceres.h>

#pragma warning(pop)

#include <cmath>

namespace
{
    constexpr double EPS = 1e-6;

    bool isFinite(const cv::Point2f& p)
    {
        return std::isfinite(p.x) &&
            std::isfinite(p.y);
    }

    struct BounceResidual
    {
        double incomingNormal;
        double incomingTangent;
        double outgoingNormal;
        double outgoingTangent;

        template <typename T>
        bool operator()(
            const T* const params,
            T* residuals) const
        {
            const T restitution = params[0];
            const T retention = params[1];

            residuals[0] =
                -restitution * T(incomingNormal)
                - T(outgoingNormal);

            residuals[1] =
                retention * T(incomingTangent)
                - T(outgoingTangent);

            return true;
        }
    };
}

void PhysicsCalibrator::addSample(
    const BounceSample& sample)
{
    if (!isFinite(sample.incomingVelocity) ||
        !isFinite(sample.outgoingVelocity) ||
        !isFinite(sample.cushionNormal) ||
        !isFinite(sample.impactPosition))
        return;

    double normalLength =
        cv::norm(sample.cushionNormal);

    double incomingSpeed =
        cv::norm(sample.incomingVelocity);

    double outgoingSpeed =
        cv::norm(sample.outgoingVelocity);

    if (normalLength <= EPS ||
        incomingSpeed <= EPS ||
        outgoingSpeed <= EPS)
        return;

    BounceSample normalized = sample;

    normalized.cushionNormal *=
        static_cast<float>(1.0 / normalLength);

    double incomingNormal =
        normalized.incomingVelocity.dot(
            normalized.cushionNormal);

    double outgoingNormal =
        normalized.outgoingVelocity.dot(
            normalized.cushionNormal);

    if (incomingNormal >= -EPS ||
        outgoingNormal <= EPS)
        return;

    samples.push_back(normalized);
}

void PhysicsCalibrator::clear()
{
    samples.clear();
}

int PhysicsCalibrator::sampleCount() const
{
    return static_cast<int>(samples.size());
}

CalibrationResult PhysicsCalibrator::calibrate() const
{
    CalibrationResult result;

    result.sampleCount = sampleCount();

    if (samples.size() < 5)
        return result;

    double params[2] = { 1.0, 1.0 };

    ceres::Problem problem;

    double normalEnergy = 0.0;
    double tangentEnergy = 0.0;

    std::vector<BounceResidual> observations;

    for (const auto& sample : samples)
    {
        const cv::Point2f normal =
            sample.cushionNormal;

        const cv::Point2f tangent(
            -normal.y,
            normal.x
        );

        double speed =
            cv::norm(sample.incomingVelocity);

        if (speed <= EPS)
            continue;

        BounceResidual observation
        {
            sample.incomingVelocity.dot(normal) / speed,
            sample.incomingVelocity.dot(tangent) / speed,
            sample.outgoingVelocity.dot(normal) / speed,
            sample.outgoingVelocity.dot(tangent) / speed
        };

        normalEnergy +=
            observation.incomingNormal *
            observation.incomingNormal;

        tangentEnergy +=
            observation.incomingTangent *
            observation.incomingTangent;

        observations.push_back(observation);
    }

    if (observations.size() < 5 ||
        normalEnergy < 0.1 ||
        tangentEnergy < 0.1)
        return result;

    for (const auto& observation : observations)
    {
        auto* cost =
            new ceres::AutoDiffCostFunction<
            BounceResidual, 2, 2>(
                new BounceResidual(observation)
            );

        problem.AddResidualBlock(
            cost,
            new ceres::HuberLoss(0.05),
            params
        );
    }

    problem.SetParameterLowerBound(params, 0, 0.0);
    problem.SetParameterLowerBound(params, 1, 0.0);

    ceres::Solver::Options options;

    options.linear_solver_type = ceres::DENSE_QR;
    options.max_num_iterations = 100;
    options.minimizer_progress_to_stdout = false;

    ceres::Solver::Summary summary;

    ceres::Solve(options, &problem, &summary);

    if (!summary.IsSolutionUsable() ||
        !std::isfinite(params[0]) ||
        !std::isfinite(params[1]))
        return result;

    double squaredError = 0.0;

    for (const auto& observation : observations)
    {
        double residuals[2]{};

        observation(params, residuals);

        squaredError +=
            residuals[0] * residuals[0] +
            residuals[1] * residuals[1];
    }

    result.normalRestitution = params[0];
    result.tangentialRetention = params[1];

    result.residualError = std::sqrt(
        squaredError /
        static_cast<double>(observations.size())
    );

    result.sampleCount =
        static_cast<int>(observations.size());

    result.valid = true;

    return result;
}
