#pragma once

#include <filesystem>

// The engine's drawn cue and struck-ball paths for each stroke of a file, as
// tools/shot_diagnosis.py and tools/accuracy_eval.py read them. No profile, no
// learning; the recorded table (felt 190,638,698,1360 and its six pockets).
//
// In, one stroke a line: key,cx,cy,dx,dy,power,side,vertical,ox,oy,radius[,x:y;x:y;...]
// (power < 0: none read). The struck ball (ox,oy) is always placed; the list
// adds the other balls.
// Out: key,object legs "x:y:type;...",cue legs. With `advice`, instead what
// the power advisor says: key,valid,pocket,best,low,high,adjust aim,low
// confidence,pocket now,entered,margin,confident,chance.
// Returns the process exit code.
int predictStrokes(const std::filesystem::path& input, const std::filesystem::path& output, bool advice = false);
