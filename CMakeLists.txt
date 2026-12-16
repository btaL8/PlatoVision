cmake_minimum_required(VERSION 3.21)
project(PlatoVision LANGUAGES CXX)

# Visual Studio users can keep using PlatoVision.slnx. This build also works with
# vcpkg on Windows (-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake)
# and with system packages on Linux, and runs the regression tests in tests/.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PLATOVISION_BUILD_APP "Build the live preview executable (needs FFmpeg)" ON)
option(PLATOVISION_BUILD_TESTS "Build the regression tests" ON)

find_package(OpenCV REQUIRED COMPONENTS core imgproc highgui)

set(PLATOVISION_SOURCES
    PlatoVision/AimDetector.cpp
    PlatoVision/BallDetector.cpp
    PlatoVision/BallPhysics.cpp
    PlatoVision/LivePhysicsCalibrator.cpp
    PlatoVision/LiveLearning.cpp
    PlatoVision/FastHough.cpp
    PlatoVision/GameSimulation.cpp
    PlatoVision/StrokePredictions.cpp
    PlatoVision/MotionLog.cpp
    PlatoVision/MotionTracker.cpp
    PlatoVision/PhysicsEngine.cpp
    PlatoVision/PocketDetector.cpp
    PlatoVision/PowerAdvisor.cpp
    PlatoVision/PreciseAim.cpp
    PlatoVision/ReboundCalibration.cpp
    PlatoVision/ShotCoverage.cpp
    PlatoVision/SpinIndicator.cpp
    PlatoVision/TableGeometry.cpp
    PlatoVision/TextOverlay.cpp
    PlatoVision/TrajectoryErrorAnalyzer.cpp
    PlatoVision/TrajectoryPipeline.cpp
    PlatoVision/TrajectoryPrecision.cpp
    PlatoVision/TrajectoryValidator.cpp
    PlatoVision/TurnIndicator.cpp
    PlatoVision/LiveView.cpp
)

add_library(platovision_core STATIC ${PLATOVISION_SOURCES})
target_include_directories(platovision_core PUBLIC PlatoVision)
target_link_libraries(platovision_core PUBLIC ${OpenCV_LIBS})
if(MSVC)
    target_compile_options(platovision_core PRIVATE /W3 /permissive-)
else()
    target_compile_options(platovision_core PRIVATE -Wall -Wextra -Wshadow)
endif()

if(PLATOVISION_BUILD_APP)
    if(WIN32)
        # vcpkg's FFmpeg package.
        find_package(FFMPEG REQUIRED)
        set(PLATOVISION_FFMPEG_INCLUDE ${FFMPEG_INCLUDE_DIRS})
        set(PLATOVISION_FFMPEG_LIBS ${FFMPEG_LIBRARIES})
        set(PLATOVISION_FFMPEG_DIRS ${FFMPEG_LIBRARY_DIRS})
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswscale)
        set(PLATOVISION_FFMPEG_LIBS PkgConfig::FFMPEG)
    endif()

    find_package(Threads REQUIRED)
    add_executable(PlatoVision PlatoVision/main.cpp PlatoVision/StreamRecorder.cpp PlatoVision/VideoReplay.cpp)
    target_include_directories(PlatoVision PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
    target_link_directories(PlatoVision PRIVATE ${PLATOVISION_FFMPEG_DIRS})
    target_link_libraries(PlatoVision PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS} Threads::Threads)
endif()

option(PLATOVISION_BUILD_TOOLS "Build offline analysis tools" ON)
if(PLATOVISION_BUILD_TOOLS)
    add_executable(remeasure_contacts tools/tests/remeasure_contacts.cpp)
    target_link_libraries(remeasure_contacts PRIVATE platovision_core)
    add_executable(post_contact_rebounds tools/tests/post_contact_rebounds.cpp)
    target_link_libraries(post_contact_rebounds PRIVATE platovision_core)
    add_executable(rebound_error_map tools/tests/rebound_error_map.cpp)
    target_link_libraries(rebound_error_map PRIVATE platovision_core)
    add_executable(rail_path_check tools/tests/rail_path_check.cpp)
    target_link_libraries(rail_path_check PRIVATE platovision_core)
    find_package(OpenCV REQUIRED COMPONENTS videoio)
    # Fits the ball physics to recorded paths with Ceres, when it is installed.
    find_package(Ceres CONFIG QUIET)
    if(Ceres_FOUND)
        add_executable(fit_ball_physics tools/tests/fit_ball_physics.cpp)
        target_link_libraries(fit_ball_physics PRIVATE platovision_core Ceres::ceres ${OpenCV_LIBS})
    endif()
    add_executable(pipeline_benchmark tools/tests/pipeline_benchmark.cpp)
    target_link_libraries(pipeline_benchmark PRIVATE platovision_core ${OpenCV_LIBS})
    # Engine paths for the strokes of the evaluation archive (tools/accuracy_eval.py).
    add_executable(replay_predict tools/tests/replay_predict.cpp)
    target_link_libraries(replay_predict PRIVATE platovision_core ${OpenCV_LIBS})
    if(PLATOVISION_BUILD_APP)
        # Recorded games are decoded with FFmpeg for their exact capture timestamps.
        add_executable(replay_video tools/tests/replay_video.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(replay_video PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(replay_video PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(replay_video PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(overlay_snapshot tools/tests/overlay_snapshot.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(overlay_snapshot PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(overlay_snapshot PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(overlay_snapshot PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(shot_review tools/tests/shot_review.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(shot_review PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(shot_review PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(shot_review PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(aim_check tools/tests/aim_check.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(aim_check PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(aim_check PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(aim_check PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(aim_trace tools/tests/aim_trace.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(aim_trace PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(aim_trace PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(aim_trace PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(shot_outcome_check tools/tests/shot_outcome_check.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(shot_outcome_check PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(shot_outcome_check PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(shot_outcome_check PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(pocket_check tools/tests/pocket_check.cpp)
        target_include_directories(pocket_check PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(pocket_check PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(pocket_check PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(track_export tools/tests/track_export.cpp PlatoVision/VideoReplay.cpp)
        target_include_directories(track_export PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(track_export PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(track_export PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(dial_readings tools/tests/dial_readings.cpp)
        target_include_directories(dial_readings PRIVATE ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(dial_readings PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(dial_readings PRIVATE platovision_core ${PLATOVISION_FFMPEG_LIBS})
        add_executable(recorder_check tools/tests/recorder_check.cpp PlatoVision/StreamRecorder.cpp)
        target_include_directories(recorder_check PRIVATE PlatoVision ${PLATOVISION_FFMPEG_INCLUDE})
        target_link_directories(recorder_check PRIVATE ${PLATOVISION_FFMPEG_DIRS})
        target_link_libraries(recorder_check PRIVATE ${OpenCV_LIBS} ${PLATOVISION_FFMPEG_LIBS})
    endif()
endif()

if(PLATOVISION_BUILD_TESTS)
    enable_testing()
    add_executable(platovision_tests tests/main.cpp tests/PhysicsTests.cpp tests/VisionTests.cpp
        tests/SpinIndicatorTests.cpp tests/LiveRecorderTests.cpp
        tests/ShotCoverageTests.cpp tests/BallPhysicsTests.cpp tests/MatchLogTests.cpp
        tests/TurnIndicatorTests.cpp tests/PowerAdvisorTests.cpp tests/GameSimulationTests.cpp
        tests/PreciseAimTests.cpp tests/LiveViewTests.cpp)
    target_link_libraries(platovision_tests PRIVATE platovision_core)
    add_test(NAME platovision_tests COMMAND platovision_tests)

    # Recorded reference shots must keep their exact predictions. See
    # tools/tests/check_replay_guard.py to review and accept a change.
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME match_logs
            COMMAND Python3::Interpreter -I -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests -p test_match_logs.py)
        add_test(NAME ask_astra
            COMMAND Python3::Interpreter -I -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests -p test_ask_astra.py)
        add_test(NAME accuracy_eval
            COMMAND Python3::Interpreter -I -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests -p test_accuracy_eval.py)
        add_test(NAME shot_diagnosis
            COMMAND Python3::Interpreter -I -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests -p test_shot_diagnosis.py)
    endif()
    if(PLATOVISION_BUILD_APP AND Python3_Interpreter_FOUND)
        add_test(NAME reference_shot_predictions
            COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/check_replay_guard.py
                $<TARGET_FILE:PlatoVision>
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/video_spin_replays.csv
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/video_spin_replays.expected.csv)
    endif()
endif()
