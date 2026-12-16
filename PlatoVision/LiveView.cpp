#include "LiveView.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace
{
    // The live values over the top of one half of the window: the shot, its last
    // rail against the law and what play has taught, and the learning so far. With
    // lines played in the game's own steps nothing is learned: the rail as
    // measured, and the chance of the pot at the charge now held.
    void drawLivePanel(cv::Mat& half, const LiveLearningView& view, bool gameSteps, const PowerAdvice& advice,
        bool holds)
    {
        const double scale = half.cols / 720.0;
        const int line = std::max(14, cvRound(30 * scale));
        const auto percent = [](double v) { return std::to_string(std::lround(100.0 * v)) + "%"; };
        const auto fixed = [](double v, int digits)
            {
                char text[32];
                std::snprintf(text, sizeof text, "%+.*f", digits, v);
                return std::string(text);
            };
        const auto plain = [](double v, int digits)
            {
                char text[32];
                std::snprintf(text, sizeof text, "%.*f", digits, v);
                return std::string(text);
            };

        std::vector<std::pair<std::string, cv::Scalar>> rows;
        const cv::Scalar white(255, 255, 255), green(120, 230, 120), amber(80, 200, 255), grey(190, 190, 190);
        rows.push_back({(view.moving ? "Shot " + std::to_string(view.shot) + " moving" : std::string("Aiming"))
            + "  Power " + (view.power ? percent(*view.power) : std::string("--"))
            + "  Spin " + fixed(view.spin, 2), white});
        if (view.moving || view.shot > 0)
            rows.push_back({"Speed " + plain(view.speed, 2) + " H/s  Travel " + plain(view.travelled, 2)
                + " H  Rails " + std::to_string(view.contactsThisShot) + (view.afterBall ? "  ball hit" : "")
                + "  Turn " + turnName(view.turn), white});
        if (view.lastContact)
        {
            const auto& c = *view.lastContact;
            rows.push_back({"Rail " + std::to_string(c.index + 1) + " " + c.rail + "  in " + plain(c.angleIn, 1)
                + "  out " + fixed(c.measured, 1) + "  speed kept " + percent(c.speedKept), white});
            if (gameSteps)
                ;
            else if (view.turn != TurnOwner::Mine)
                rows.push_back({std::string("turn ") + turnName(view.turn) + ": not learned", grey});
            else if (c.afterBall)
                rows.push_back({"after a ball: not learned", grey});
            else if (c.firstRailMissed)
                rows.push_back({"first rail not seen: not learned", grey});
            else
                rows.push_back({"law " + fixed(c.law, 1) + " (" + fixed(c.measured - c.law, 1) + ")  learned "
                    + fixed(c.learned, 1) + " (" + fixed(c.measured - c.learned, 1) + ")",
                    std::abs(c.measured - c.learned) <= std::abs(c.measured - c.law) ? green : amber});
        }
        if (gameSteps)
        {
            if (!view.moving && advice.valid && advice.current.chance >= 0.0f)
                rows.push_back({"Pot chance " + percent(advice.current.chance)
                    + (advice.best ? "  best charge " + percent(*advice.best) : std::string()),
                    advice.current.chance >= PowerAdvisor::confidentChance ? green : amber});
            if (!view.moving && advice.valid)
                rows.push_back({"Line holds " + percent(advice.steady), holds ? green : amber});
            rows.push_back({"Lines: the game's own steps", grey});
        }
        else
            rows.push_back({view.learnedContacts == 0 ? std::string("Learning: waiting for clean rail contacts")
            : "Learning " + std::to_string(view.learnedContacts) + " rails: law " + plain(view.lawError, 2)
                + " -> learned " + plain(view.learnedError, 2) + " deg, " + std::to_string(view.activeCells) + " cells",
            view.learnedError <= view.lawError ? green : amber});

        const int height = line * static_cast<int>(rows.size()) + line / 2;
        cv::Mat band = half(cv::Rect(0, 0, half.cols, std::min(height, half.rows)));
        band *= 0.35;
        const double font = 0.62 * scale;
        const int thickness = std::max(1, cvRound(1.6 * scale));
        for (std::size_t i = 0; i < rows.size(); ++i)
            cv::putText(half, rows[i].first, {cvRound(10 * scale), line * static_cast<int>(i + 1)},
                cv::FONT_HERSHEY_SIMPLEX, font, rows[i].second, thickness, cv::LINE_AA);
    }
}

cv::Mat LiveView::compose(const cv::Mat& live, const cv::Mat& analyzed, std::uint64_t analyzedSequence, cv::Size half,
    const LiveHelp* help)
{
    // Both halves are scaled to the height the window shows before they are
    // joined, instead of joining two full phone frames (2160 x 2460) and
    // leaving the window to shrink them: on an idle laptop a displayed frame
    // took 19.3 ms that way and 15.7 ms this way, with imshow itself 4.0 ms ->
    // 0.3 ms. In live play the display ran near 27 FPS against analysis near
    // 38. INTER_AREA keeps one-pixel overlay lines visible; the analyzed half
    // is scaled once per result.
    cv::Mat scaledLive;
    cv::resize(live, scaledLive, half, 0, 0, cv::INTER_AREA);
    cv::Mat view;
    if (!help)
    {
        cv::hconcat(scaledLive, scaledLive, view);
        return view;
    }
    const bool linesMatch = analyzed.size() == live.size();
    if (linesMatch && (analyzedSequence != scaledAnalysis_ || scaledLines_.size() != half))
    {
        cv::resize(analyzed, scaledLines_, half, 0, 0, cv::INTER_AREA);
        scaledAnalysis_ = analyzedSequence;
    }
    cv::hconcat(linesMatch ? scaledLines_ : scaledLive, scaledLive, view);
    auto left = view(cv::Rect(0, 0, half.width, half.height));
    auto right = view(cv::Rect(half.width, 0, half.width, half.height));
    drawLivePanel(left, help->learning, help->gameSteps, help->advice, help->holds);
    drawLivePanel(right, help->learning, help->gameSteps, help->advice, help->holds);
    cv::line(view, {half.width, 0}, {half.width, view.rows - 1}, {40, 40, 40}, 2);
    return view;
}
