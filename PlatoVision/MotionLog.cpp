#include "MotionLog.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

std::string localTimeNow()
{
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    std::ostringstream text;
    text << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
    return text.str();
}

bool appendMatchMark(const std::filesystem::path& session, const MatchMark& mark)
{
    std::error_code error;
    std::filesystem::create_directories(session, error);
    const auto path = session / "matches.csv";
    const bool fresh = !std::filesystem::exists(path, error);
    std::ofstream out(path, std::ios::app);
    if (!out)
        return false;
    out.imbue(std::locale::classic());
    if (fresh)
        out << "capture_time_s,local_time,event,detail\n";
    std::string detail = mark.detail;
    std::replace(detail.begin(), detail.end(), ',', ';');
    out << std::fixed << std::setprecision(3) << mark.time << ',' << mark.localTime << ','
        << mark.event << ',' << detail << '\n';
    out.flush();
    return static_cast<bool>(out);
}
