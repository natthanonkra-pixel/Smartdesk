# SmartDesk — Smart Exam Proctoring System

**English** | [ภาษาไทย](README.th.md)

SmartDesk is a computer engineering project that helps exam instructors detect suspicious behavior during an exam. A webcam at the student's desk feeds into a C++ / OpenCV pipeline that first **verifies the student's identity**, then **monitors behavior** in real time. Every event is logged to SQLite, exported as JSON, and displayed live on a **web dashboard** for the instructor.

> **Status:** A working end-to-end prototype on a single PC (camera → detection → logging → dashboard), which has passed integration testing (Phase 5). What's still missing is real ESP32 hardware for physical alerts, and showing the mismatched person's photo on the dashboard. See [Roadmap](#roadmap).

<!-- TODO: add a demo GIF or screenshots under docs/ and link them here, e.g. ![demo](docs/demo.gif) -->

## Features

| Feature | Status |
|---|---|
| Real-time face detection (OpenCV DNN, SSD) | ✅ Done |
| Behavior rules: no face, multiple faces, turned head too long | ✅ Done |
| Turn detection via YuNet landmarks with smoothing + hysteresis to prevent flicker | ✅ Done |
| Event logging to SQLite (`behavior_log` table) | ✅ Done |
| Face verification before the exam starts (YuNet + SFace embedding) | ✅ Done |
| **Periodic re-verification during the exam** (every 30s) to catch a mid-exam person swap | ✅ Done |
| Student face enrollment tool | ✅ Done |
| Status export to `status.json` for the dashboard | ✅ Done |
| **Web dashboard for the instructor** (HTML/JS) with live status and a severity-colored alert table | ✅ Done |
| **Exam lock on identity mismatch** (both at start and mid-exam) with a dashboard alert | ✅ Done |
| Showing the mismatched person's photo on the dashboard | 🚧 Planned |
| ESP32 hardware alert (red LED + silent buzzer over USB serial) | 🚧 Planned (no board yet) |

## How It Works

```mermaid
flowchart LR
  subgraph A["Zone A: Student Desk"]
    CAM[Webcam]
  end
  subgraph B["Zone B: Instructor Desk (PC)"]
    CV["C++ / OpenCV<br/>Identity verification + behavior rules"]
    DB[(SQLite)]
    JSON[status.json]
    DASH["Web Dashboard"]
    ESP["ESP32 + LED / Buzzer<br/>(planned)"]
  end
  CAM --> CV
  CV --> DB
  DB --> JSON
  JSON --> DASH
  CV -.USB serial.-> ESP
```

**1. Identity Verification (at exam start, and periodically during the exam)** A student's face is enrolled once via `enroll_student`, which stores an SFace embedding in the `students` table. At the start of an exam, the system captures a live face over several stable frames (15 in a row), builds an embedding, and compares it to the stored one using cosine similarity (threshold 0.363). The result is logged as `identity_verified` or `identity_mismatch`. To catch a person swap after the initial check passes, the system also re-verifies every 30 seconds throughout the exam.

**2. Behavior Monitoring (during the exam)**

| Rule | Condition |
|---|---|
| No face | No face detected for longer than a configured duration (default 5s) |
| Multiple faces | More than one face detected in a frame |
| Turned head | The nose-to-eye distance ratio from YuNet landmarks stays below a threshold for longer than a configured duration (default 5s) |

Turn detection uses a 5-frame moving average and separate enter/exit thresholds (hysteresis), which fixes the box-flickering issue caused by using raw per-frame confidence directly. All parameters are constants near the top of `test_camera.cpp` and are tunable.

**3. On Identity Mismatch — Exam Lock** Whether it happens at the start of the exam or mid-exam (via re-verification), the system logs `identity_mismatch` and holds an "EXAM LOCKED" message on the camera window, continuously exporting the locked status to the dashboard until the instructor presses `Q` to confirm the unlock/exit.

**4. Logging and Export** All events (`no_face`, `multiple_faces`, `turned_face`, `identity_verified`, `identity_mismatch`) are logged to the `behavior_log` table (`id`, `timestamp`, `student_id`, `event_type`, `severity`, `note`), and the system writes `status.json` (including `identity_verified`, `student_name`, `alert_active`, `exam_locked`, `mismatch_score`) for the dashboard to poll every 1.5 seconds.

## Web Dashboard

Run with `python -m http.server` and open `http://localhost:8000`. The dashboard shows:

- Face count, image clarity (confidence converted to a % with a plain-language label like "Good"), identity verification status, and student name
- A red alert banner whenever an abnormal event occurs or the exam is locked
- A full event history table, color-coded by severity

## Tech Stack

- **C++17**, **OpenCV 4.12** (DNN module, FFmpeg for video file reading)
- **Models:** YuNet (face detection + landmarks), SFace (face recognition), Caffe SSD `res10_300x300` (face detection)
- **SQLite 3** for the event log and student database
- **CMake** + **vcpkg** on Windows (MSVC)
- **HTML / JavaScript** web dashboard, served via `python -m http.server`
- **ESP32** (Arduino) for physical alerts (planned)

## Project Structure

```
.
├── CMakeLists.txt
├── test_camera.cpp        # Main program: identity verification + behavior detection + status.json export
├── enroll_student.cpp     # Enrolls a student's face into SQLite
├── verify_test.cpp        # Standalone face verification test
├── index.html             # Instructor web dashboard
├── deploy.prototxt        # SSD face detector config
├── res10_300x300_ssd_iter_140000.caffemodel
├── face_detection_yunet_2023mar.onnx
├── face_recognition_sface_2021dec.onnx
└── haarcascade_frontalface_default.xml
```

## Building

**Requirements (Windows):** Visual Studio Build Tools (MSVC), CMake, Git, [vcpkg](https://github.com/microsoft/vcpkg), and Python (to serve the dashboard)

```powershell
# 1. Install dependencies (FFmpeg is required for video file reading)
vcpkg install "opencv4[ffmpeg]" sqlite3

# 2. Configure and build (adjust the vcpkg path to match your machine)
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

The built executables (`test_camera`, `enroll_student`, `verify_test`) will be under the `build/` folder.

## Usage

1. **Enroll a student:** Run `enroll_student`, enter a name, look at the camera, and press `SPACE` to save (`Q` to cancel). This creates `smartdesk.db` with the student's embedding.
2. **Open the dashboard:** Run `python -m http.server` in the project folder, then open `http://localhost:8000` in a browser.
3. **Run the system:** Run `test_camera` and enter the student ID. It verifies identity first, then starts behavior monitoring and periodic re-verification. Press `Q` to exit (or to confirm unlocking if the exam is locked).
4. **View results:** Watch the live dashboard, or open `smartdesk.db` with [DB Browser for SQLite](https://sqlitebrowser.org/) to see the full `behavior_log` history.

The video source (webcam index or video file path) is set in `test_camera.cpp`. If testing with an iPhone-recorded video, convert the HEVC `.MOV` file to H.264 `.mp4` first.

## Phase 5 — Integration Test Results

Tested on a single PC, running the camera pipeline, SQLite, and dashboard concurrently.

| # | Scenario | Expected Result | Actual Result |
|---|---|---|---|
| 1 | Sit normally in front of the camera | face_count=1, no alert, identity verified | ✅ As expected |
| 2 | Turn head away for over 5 seconds | `turned_face` logged, dashboard banner fires | ✅ As expected (after a fix) |
| 3 | Turn briefly then turn back (< 5s) | No event logged, no banner | ✅ As expected (after a fix) |
| 4 | A second person enters the frame | `multiple_faces` logged, dashboard banner fires | ✅ As expected (after a fix) |
| 5 | No face in frame (student leaves) | `no_face` logged, dashboard banner fires | ✅ As expected (after a fix) |
| 6 | A different person sits down from the start (not enrolled) | `identity_mismatch` logged, exam locks | ✅ As expected (after implementing exam-lock) |
| 7 | Person swapped mid-exam (passed initial verification) | Re-verification catches it, exam locks | ✅ As expected (after implementing re-verify) |

**Bugs found during testing:** Scenarios 2, 4, and 5 shared the same root cause — `alert_active` in `status.json` was only wired to the "turned face" state, so other event types (multiple faces, no face) didn't trigger the banner. It was also found that the banner fired instantly instead of waiting for the same 5-second confirmation window the DB log waits for. Fixed by keying `alert_active` off each event's "confirmed" flag rather than the raw detection state.

## Privacy

Face photos, the SQLite database, and test videos are **not** included in this repository (see `.gitignore`). Enroll your own test face locally. The face models are third-party files from the OpenCV model zoo and their original authors.

## Known Limitations

- Single-PC prototype — the camera and instructor station aren't yet separate devices, creating a single point of failure
- Rule thresholds were manually tuned on a small set of videos and may produce false positives in poor lighting or unusual camera angles (e.g. looking down at paper can be mistaken for turning away)
- The student ID must be typed in manually at startup; there's no registration flow beyond `enroll_student`
- No real ESP32 hardware yet — the red-light/buzzer alert is simulated via `status.json` and the dashboard only
- Only tested with one enrolled student (Natthanon) so far; not yet tested with multiple students
- On a mismatch, the system doesn't yet show the mismatched person's photo on the dashboard (only a similarity score is logged)

## Roadmap

- [ ] Show the mismatched person's photo on the dashboard (capture the frame on mismatch)
- [ ] ESP32 over USB serial: red LED and silent buzzer
- [ ] Test with multiple enrolled students
- [ ] Reproducible builds via a `vcpkg.json` manifest

## Author

GitHub: [@natthanonkra](https://github.com/natthanonkra)
