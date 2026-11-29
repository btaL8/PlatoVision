#pragma once

namespace TrajectoryErrorAnalyzer
{
    // Replay recorded launches and up to three measured cushion contacts.
    // Writes a diagnostic CSV to stdout and input errors to stderr.
    int analyzeCsv(const char* path);
}
