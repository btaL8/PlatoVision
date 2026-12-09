#pragma once

#include "PhysicsEngine.h"
#include "MotionTracker.h"
#include "TurnIndicator.h"

#include <array>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

class LivePhysicsProfile
{
public:
    static std::shared_ptr<const LivePhysicsProfile> load(const std::filesystem::path& path);

    bool matches(const cv::Rect& table, float ballRadius) const;
    bool usesLegacyBounds() const { return legacyBounds_; }
    cv::Rect2f adjustBounds(const cv::Rect2f& bounds, const cv::Rect& table) const;

    std::optional<cv::Point2f> rebound(const cv::Point2f& reflected, const cv::Point2f& normal,
        int ordinal, const cv::Point2f& previousNormal, std::optional<float> power) const;

private:
    struct Rule
    {
        int ordinal;
        int previous;
        int wall;
        float restitution;
        float tangential;
        float minAngle;
        float maxAngle;
        float minPower;
        float maxPower;
        float highRestitution, highTangential;
        bool variesWithPower;
    };

    bool legacyBounds_ = false;
    float aspect_ = 0.0f;
    float radiusFraction_ = 0.0f;
    std::array<float, 4> offsets_{};
    std::vector<Rule> rules_;
};

class LivePhysicsCalibrator
{
public:
    // `source` goes into matches.csv: "live", "live recording=<file>" or
    // "replay recording=<file>" (MotionLog.h).
    explicit LivePhysicsCalibrator(std::filesystem::path output, std::string source = "live");
    ~LivePhysicsCalibrator();

    LivePhysicsCalibrator(const LivePhysicsCalibrator&) = delete;
    LivePhysicsCalibrator& operator=(const LivePhysicsCalibrator&) = delete;

    // Only the analysis thread feeds measurements. File I/O and profile
    // loading are done by the worker.
    void observe(double timestamp, const cv::Rect& rect, const TableModel& table,
        const DetectedBall& cue, cv::Point2f position, std::span<const DetectedBall> balls,
        const DetectedAim& aim, std::optional<float> power, const TimedCueMotion& motion,
        const cv::Mat& frame = {});
    void observeSkippedPower(double timestamp, const cv::Rect& table, float power);
    // Analysis thread, every frame, before observe() for the same frame:
    // whose turn the player bar showed. A shot is saved only when the
    // second before the cue ball moved showed the owner's turn throughout.
    void observeTurn(double timestamp, TurnOwner owner);
    int selectSpinIndicator(cv::Rect region, cv::Size selectionFrame, const cv::Mat& preview = {});
    void labelNextShot(int key) noexcept;
    float previewSideSpin(double timestamp) const; // Analysis thread only.
    // The dial's up reading (follow above zero), where the dial was read and
    // agrees with a pressed key; zero otherwise. Analysis thread only.
    float previewVerticalSpin(double timestamp) const;
    const std::filesystem::path& sessionDirectory() const;
    void interrupt();
    // Analysis thread, after observe() for the same frame: the guide drawn
    // for it. The guide of the last aim armed at rest goes with the next
    // motion in motions.csv when it is at most 0.60 s old.
    void notePrediction(double timestamp, const PhysicsResult& prediction);
    // Any thread: the next analysed frame starts a new match (the N key).
    void startNewMatch() noexcept;
    // Why the run ended, written as the end mark when the calibrator closes.
    void setEndReason(std::string reason);
    std::shared_ptr<const LivePhysicsProfile> profile() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
