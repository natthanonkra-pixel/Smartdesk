# SmartDesk — Smart Exam Desk System

**English** | [ภาษาไทย](README.th.md)

SmartDesk is a computer engineering project that helps invigilators detect suspicious behavior during exams. A webcam at the student desk feeds a C++ / OpenCV pipeline that first **verifies the student's identity** and then **monitors behavior** in real time. Every event is logged to SQLite and exported as JSON for an instructor-side web dashboard.

> **Status:** working prototype running on a single PC. Hardware alerts (ESP32) and the web dashboard are planned; see the [Roadmap](#roadmap).

<!-- TODO: add a demo GIF or screenshots to docs/ and link them here, e.g. ![demo](docs/demo.gif) -->

## Features

| Feature | Status |
|---|---|
| Real-time face detection (OpenCV DNN, SSD) | ✅ Done |
| Behavior rules: no face, multiple faces, head turned too long | ✅ Done |
| Head-turn detection from YuNet landmarks, with smoothing and hysteresis to avoid flicker | ✅ Done |
| Event logging to SQLite (`behavior_log` table) | ✅ Done |
| Face verification before the exam (YuNet + SFace embeddings) | ✅ Done |
| Student enrollment tool | ✅ Done |
| Export of status to `status.json` for the dashboard | ✅ Done |
| Instructor web dashboard (HTML/JS) | 🚧 Planned |
| ESP32 alerts (red LED + silent buzzer over USB serial) | 🚧 Planned |
| Exam lock and alert on identity mismatch | 🚧 Planned |

## How it works

```mermaid
flowchart LR
  subgraph A["Zone A: student desk"]
    CAM[Webcam]
  end
  subgraph B["Zone B: instructor desk (PC)"]
    CV["C++ / OpenCV<br/>verification + behavior rules"]
    DB[(SQLite)]
    JSON[status.json]
    DASH["Web dashboard<br/>(planned)"]
    ESP["ESP32 + LED / buzzer<br/>(planned)"]
  end
  CAM --> CV
  CV --> DB
  DB --> JSON
  JSON --> DASH
  CV -.USB serial.-> ESP
```

**1. Identity verification (before the exam).** The student's face is enrolled once with `enroll_student`, which stores a SFace embedding in the `students` table. At the start of an exam, the live face is captured over several stable frames, embedded, and compared with the stored embedding using cosine similarity (threshold 0.363). The result is logged as `identity_verified` or `identity_mismatch`.

**2. Behavior monitoring (during the exam).**

| Rule | Trigger |
|---|---|
| No face | No face detected for longer than a set time (5 s by default) |
| Multiple faces | More than one face in the frame |
| Head turned | Nose-to-eye distance ratio from YuNet landmarks stays below a threshold for a set time (5 s by default) |

Head-turn detection uses a 5-frame moving average and separate enter/exit thresholds (hysteresis), which fixed the flickering seen with raw per-frame confidence. All thresholds are constants near the top of `test_camera.cpp` and can be tuned.

**3. Logging and export.** Events go to the `behavior_log` table (`id`, `timestamp`, `student_id`, `event_type`, `severity`, `note`). The pipeline also writes `status.json` (including `identity_verified` and `student_name`) for the dashboard to read.

## Tech stack

- **C++17**, **OpenCV 4.12** (DNN module, FFmpeg for video files)
- **Models:** YuNet (face detection + landmarks), SFace (face recognition), Caffe SSD `res10_300x300` (face detection)
- **SQLite 3** for logging and the student database
- **CMake** + **vcpkg** on Windows (MSVC)
- **HTML / JavaScript** dashboard (planned) served with `python -m http.server`
- **ESP32** (Arduino) for physical alerts (planned)

## Project structure

```
.
├── CMakeLists.txt
├── test_camera.cpp        # main pipeline: verification + behavior monitoring
├── enroll_student.cpp     # register a student's face into SQLite
├── verify_test.cpp        # standalone face verification test
├── deploy.prototxt        # SSD face detector config
├── res10_300x300_ssd_iter_140000.caffemodel
├── face_detection_yunet_2023mar.onnx
├── face_recognition_sface_2021dec.onnx
└── haarcascade_frontalface_default.xml
```

## Build

**Prerequisites (Windows):** Visual Studio Build Tools (MSVC), CMake, Git, and [vcpkg](https://github.com/microsoft/vcpkg).

```powershell
# 1. Install dependencies (FFmpeg support is needed to read video files)
vcpkg install "opencv4[ffmpeg]" sqlite3

# 2. Configure and build (adjust the vcpkg path)
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

The executables (`test_camera`, `enroll_student`, `verify_test`) are created under `build/`.

## Usage

1. **Enroll a student:** run `enroll_student`, enter a name, look at the camera, and press `SPACE` to capture (`Q` to cancel). This creates `smartdesk.db` with the student's embedding.
2. **Run the system:** run `test_camera` and enter the student ID. It verifies the face first, then starts behavior monitoring. Press `Q` to quit.
3. **Inspect results:** open `smartdesk.db` with [DB Browser for SQLite](https://sqlitebrowser.org/) to see `behavior_log`, or read the generated `status.json`.

The video source (webcam index or a video file path) is set in `test_camera.cpp`. If you test with iPhone footage, convert HEVC `.MOV` files to H.264 `.mp4` first.

## Privacy

Face images, the SQLite database, and test videos are **not** included in this repository (see `.gitignore`). Enroll your own test face locally. The face models are third-party files from the OpenCV model zoo and their original authors.

## Known limitations

- Prototype on a single PC; the camera and instructor station are not yet separate devices, so there is a single point of failure.
- Rule thresholds are tuned by hand on a small set of recordings; false positives are expected under poor lighting or unusual camera angles.
- The student ID is entered manually at startup; there is no registration flow beyond `enroll_student`.
- On identity mismatch the program currently exits; the exam-lock and instructor alert are not implemented yet.

## Roadmap

- [ ] Web dashboard: alert table colored by severity, verification badge, polling `status.json`
- [ ] ESP32 over USB serial: red LED and silent buzzer alerts
- [ ] Exam lock and mismatch photo on the dashboard
- [ ] Full integration test (CV + SQLite + dashboard + ESP32) with latency and false-positive measurements
- [ ] Reproducible build with a `vcpkg.json` manifest

## Author

GitHub: [@natthanonkra-pixel](https://github.com/natthanonkra-pixel)
