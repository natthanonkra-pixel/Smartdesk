#include <opencv2/opencv.hpp>
#include <opencv2/objdetect.hpp>
#include <opencv2/dnn.hpp>
#include <iostream>
#include <chrono>
#define NOMINMAX
#include <windows.h>
#include <deque>
#include <sqlite3.h>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <fstream>

const std::string YUNET_MODEL = "C:/Users/Administrator/Desktop/Smartdesk/face_detection_yunet_2023mar.onnx";
const std::string SFACE_MODEL = "C:/Users/Administrator/Desktop/Smartdesk/face_recognition_sface_2021dec.onnx";
const double COSINE_THRESHOLD = 0.363;
const std::string MISMATCH_PHOTO_PATH = "C:/Users/Administrator/Desktop/Smartdesk/mismatch_latest.jpg"; // ที่อยู่เต็ม ไว้เซฟรูป
const std::string MISMATCH_PHOTO_NAME = "mismatch_latest.jpg"; // ชื่อสั้น ไว้ส่งให้ dashboard
// ===== คืนค่าเวลาปัจจุบันเป็น string รูปแบบ "YYYY-MM-DD HH:MM:SS" =====
std::string currentTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf;
    localtime_s(&tmBuf, &t);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

// ===== insert record ลงตาราง behavior_log =====
// student_id ยังไม่มีระบบระบุตัวตนจริง เลยใส่ค่า placeholder ไปก่อน
// (ตอนต่อกล้อง Zone A จริงๆ ค่อยเปลี่ยนเป็นรหัสนักเรียนจริง)
void logEvent(sqlite3* db, const std::string& studentId, const std::string& eventType,
              int severity, const std::string& note) {
    const char* sql = "INSERT INTO behavior_log (timestamp, student_id, event_type, severity, note) "
                       "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt* stmt = nullptr;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "[DB Error] prepare ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
        return;
    }

    std::string ts = currentTimestamp();
    sqlite3_bind_text(stmt, 1, ts.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, studentId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, eventType.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, severity);
    sqlite3_bind_text(stmt, 5, note.c_str(), -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt) != SQLITE_DONE) {
        std::cerr << "[DB Error] insert ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
    }

    sqlite3_finalize(stmt);
}
// ===== แปลง string ตัวเลขคั่นด้วย comma กลับเป็น cv::Mat (1xN, CV_32F) =====
// (ด้านกลับของ embeddingToString ใน enroll_student.cpp)
cv::Mat stringToEmbedding(const std::string& str) {
    std::vector<float> values;
    std::stringstream ss(str);
    std::string token;
    while (std::getline(ss, token, ',')) {
        values.push_back(std::stof(token));
    }
    cv::Mat embedding(1, (int)values.size(), CV_32F);
    for (size_t i = 0; i < values.size(); i++) {
        embedding.at<float>(0, (int)i) = values[i];
    }
    return embedding;
}

// ===== ดึง embedding + ชื่อของ student_id จาก SQLite =====
// คืนค่า true ถ้าพบ, เขียนผลลัพธ์ลง outEmbedding และ outName
    bool loadStudentEmbedding(sqlite3* db, const std::string& studentId,
                           cv::Mat& outEmbedding, std::string& outName) {
    const char* sql = "SELECT name, embedding FROM students WHERE student_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "[DB Error] prepare ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
        return false;
    }
    sqlite3_bind_text(stmt, 1, studentId.c_str(), -1, SQLITE_TRANSIENT);

    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        outName = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        std::string embeddingStr = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        outEmbedding = stringToEmbedding(embeddingStr);
        found = true;
    }
    sqlite3_finalize(stmt);
    return found;
}
// ===== ดึงนักศึกษาที่ลงทะเบียนไว้ทุกคน (ใช้ตอนสแกนหน้าเพื่อระบุตัวตน) =====
struct EnrolledStudent {
    std::string id;
    std::string name;
    cv::Mat embedding;
};

std::vector<EnrolledStudent> loadAllStudents(sqlite3* db) {
    std::vector<EnrolledStudent> result;
    const char* sql = "SELECT student_id, name, embedding FROM students;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "[DB Error] prepare ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
        return result;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* id   = sqlite3_column_text(stmt, 0);
        const unsigned char* name = sqlite3_column_text(stmt, 1);
        const unsigned char* emb  = sqlite3_column_text(stmt, 2);
        if (!id || !name || !emb) continue; // ข้ามแถวที่ข้อมูลไม่ครบ
        EnrolledStudent s;
        s.id = reinterpret_cast<const char*>(id);
        s.name = reinterpret_cast<const char*>(name);
        s.embedding = stringToEmbedding(reinterpret_cast<const char*>(emb));
        result.push_back(s);
    }
    sqlite3_finalize(stmt);
    return result;
}
// ===== escape string ให้ปลอดภัยสำหรับใส่ใน JSON =====
std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:   out += c;      break;
        }
    }
    return out;
}

// ===== Phase 3: query behavior_log ล่าสุด N แถวจาก SQLite แล้วเขียนทับ status.json =====
// เรียกทุก 1-2 วินาที (คุมความถี่จาก loop หลัก ไม่ query ทุกเฟรม เพราะ query จาก SQLite ทุกเฟรมจะหนักเกินไป)
    void exportStatusJson(sqlite3* db, const std::string& jsonPath,
                       int faceCount, double smoothedConf, bool showOrangeBox,
                       bool lowConfAlertShown, bool noFaceAlertShown,
                       const std::string& studentName, bool identityVerified,
                       bool examLocked = false, double examLockScore = 0.0) {
    const char* sql = "SELECT id, timestamp, student_id, event_type, severity, note "
                       "FROM behavior_log ORDER BY id DESC LIMIT 20;";
    sqlite3_stmt* stmt = nullptr;

    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "[DB Error] query status.json ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
        return;
    }

    std::ostringstream json;
    json << "{\n";
    json << "  \"updated_at\": \"" << jsonEscape(currentTimestamp()) << "\",\n";
    json << "  \"live_status\": {\n";
    json << "    \"face_count\": " << faceCount << ",\n";
    json << "    \"confidence\": " << smoothedConf << ",\n";
    bool alertActive = lowConfAlertShown || noFaceAlertShown || examLocked || (faceCount > 1);
    json << "  \"alert_active\": " << (alertActive ? "true" : "false") << ",\n";
    json << "    \"identity_verified\": " << (identityVerified ? "true" : "false") << ",\n";
    json << "    \"exam_locked\": " << (examLocked ? "true" : "false") << ",\n";
    json << "    \"mismatch_photo\": \"" << (examLocked ? MISMATCH_PHOTO_NAME : "") << "\",\n";
    json << "    \"student_name\": \"" << jsonEscape(studentName) << "\"\n";
    json << "  },\n";
    json << "  \"alerts\": [\n";

    bool first = true;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (!first) json << ",\n";
        first = false;

        int id = sqlite3_column_int(stmt, 0);
        const unsigned char* ts = sqlite3_column_text(stmt, 1);
        const unsigned char* studentId = sqlite3_column_text(stmt, 2);
        const unsigned char* eventType = sqlite3_column_text(stmt, 3);
        int severity = sqlite3_column_int(stmt, 4);
        const unsigned char* note = sqlite3_column_text(stmt, 5);

        json << "    {\n";
        json << "      \"id\": " << id << ",\n";
        json << "      \"timestamp\": \"" << jsonEscape(reinterpret_cast<const char*>(ts)) << "\",\n";
        json << "      \"student_id\": \"" << jsonEscape(reinterpret_cast<const char*>(studentId)) << "\",\n";
        json << "      \"event_type\": \"" << jsonEscape(reinterpret_cast<const char*>(eventType)) << "\",\n";
        json << "      \"severity\": " << severity << ",\n";
        json << "      \"note\": \"" << jsonEscape(reinterpret_cast<const char*>(note)) << "\"\n";
        json << "    }";
    }
    sqlite3_finalize(stmt);

    json << "\n  ]\n";
    json << "}\n";

    // เขียนทับไฟล์ (overwrite ทุกครั้ง ตามที่ dashboard จะ poll ด้วย fetch())
    std::ofstream outFile(jsonPath, std::ios::out | std::ios::trunc);
    if (!outFile.is_open()) {
        std::cerr << "[JSON Error] เขียนไฟล์ไม่ได้: " << jsonPath << std::endl;
        return;
    }
    outFile << json.str();
    outFile.close();
}

int main() {
    SetConsoleOutputCP(CP_UTF8);  // แก้ปัญหาตัวอักษรไทยเพี้ยนใน terminal

    // ===== เปิด/สร้างฐานข้อมูล SQLite =====
    sqlite3* db = nullptr;
    if (sqlite3_open("C:/Users/Administrator/Desktop/Smartdesk/smartdesk.db", &db) != SQLITE_OK) {
        std::cerr << "เปิดฐานข้อมูลไม่ได้: " << sqlite3_errmsg(db) << std::endl;
        return -1;
    }

    const char* createTableSql =
        "CREATE TABLE IF NOT EXISTS behavior_log ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "timestamp TEXT,"
        "student_id TEXT,"
        "event_type TEXT,"
        "severity INTEGER,"
        "note TEXT"
        ");";
    char* errMsg = nullptr;
    if (sqlite3_exec(db, createTableSql, nullptr, nullptr, &errMsg) != SQLITE_OK) {
        std::cerr << "สร้างตารางไม่ได้: " << errMsg << std::endl;
        sqlite3_free(errMsg);
        sqlite3_close(db);
        return -1;
    }

std::string STUDENT_ID = "unknown"; // จะถูกตั้งค่าจากผลสแกนหน้า

    // ===== Phase 3: ตั้งค่า export JSON =====
    const std::string STATUS_JSON_PATH = "C:/Users/Administrator/Desktop/Smartdesk/status.json";
    const double JSON_EXPORT_INTERVAL_SECONDS = 1.5; // เขียนทับทุก 1.5 วินาที ตามแผน (1-2 วิ)
    auto lastJsonExportTime = std::chrono::steady_clock::now();

    cv::VideoCapture cap(0);

    if (!cap.isOpened()) {
        std::cerr << "เปิดไฟล์วิดีโอไม่ได้" << std::endl;
        return -1;
    }

    cv::dnn::Net net = cv::dnn::readNetFromCaffe(
        "C:/Users/Administrator/Desktop/Smartdesk/deploy.prototxt",
        "C:/Users/Administrator/Desktop/Smartdesk/res10_300x300_ssd_iter_140000.caffemodel"
    );

    if (net.empty()) {
        std::cerr << "โหลดโมเดล DNN ไม่ได้" << std::endl;
        return -1;
    }

    cv::namedWindow("SmartDesk - Face Detection", cv::WINDOW_NORMAL);
    cv::resizeWindow("SmartDesk - Face Detection", 960, 720);

        // ===== Face Verification: โหลดโมเดล YuNet + SFace =====
    cv::Ptr<cv::FaceDetectorYN> detector = cv::FaceDetectorYN::create(
        YUNET_MODEL, "", cv::Size(320, 320), 0.9f, 0.3f, 5000
    );
    if (detector.empty()) {
        std::cerr << "โหลดโมเดล YuNet ไม่ได้ ตรวจสอบ path: " << YUNET_MODEL << std::endl;
        sqlite3_close(db);
        return -1;
    }

    cv::Ptr<cv::FaceRecognizerSF> recognizer = cv::FaceRecognizerSF::create(
        SFACE_MODEL, "", cv::dnn::DNN_BACKEND_OPENCV, cv::dnn::DNN_TARGET_CPU
    );
    if (recognizer.empty()) {
        std::cerr << "โหลดโมเดล SFace ไม่ได้ ตรวจสอบ path: " << SFACE_MODEL << std::endl;
        sqlite3_close(db);
        return -1;
    }

    // ===== โหลดนักศึกษาทุกคนที่ลงทะเบียนไว้ =====
    std::vector<EnrolledStudent> students = loadAllStudents(db);
    if (students.empty()) {
        std::cerr << "ยังไม่มีนักศึกษาที่ลงทะเบียน กรุณาลงทะเบียนก่อน (enroll_student.exe)" << std::endl;
        sqlite3_close(db);
        return -1;
    }
    std::cout << "โหลดนักศึกษาที่ลงทะเบียนแล้ว " << students.size()
              << " คน - เริ่มสแกนหน้าเพื่อระบุตัวตน..." << std::endl;

    // ค่าชุดนี้จะถูกตั้งหลังสแกนผ่าน แล้ว re-verify ใช้ต่อ (เทียบกับคนนี้คนเดียว)
    cv::Mat storedEmbedding;
    std::string storedName;

    // ===== Verification loop: auto-verify เมื่อเจอ 1 หน้าชัดเจนต่อเนื่อง =====
    detector->setInputSize(cv::Size((int)cap.get(cv::CAP_PROP_FRAME_WIDTH),
                                     (int)cap.get(cv::CAP_PROP_FRAME_HEIGHT)));

    const int STABLE_FRAMES_REQUIRED = 15; // ต้องเจอหน้าเดียวนิ่งๆ ติดกัน 15 เฟรม ก่อน auto-verify
    int stableFrameCount = 0;
    bool verified = false;

    cv::Mat verifyFrame;
    while (!verified) {
        cap >> verifyFrame;
        if (verifyFrame.empty()) break;

        cv::Mat faces;
        detector->detect(verifyFrame, faces);
        bool hasFace = (faces.rows == 1);

        cv::Mat display = verifyFrame.clone();
        std::string msg = hasFace
            ? "กำลังตรวจสอบตัวตน... (" + std::to_string(stableFrameCount) + "/" + std::to_string(STABLE_FRAMES_REQUIRED) + ")"
            : "ต้องเห็นหน้าเดียวพอดีในกล้อง (เจอ: " + std::to_string(faces.rows) + ")";
        cv::putText(display, msg, cv::Point(10, 30), cv::FONT_HERSHEY_SIMPLEX, 0.7,
                    hasFace ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);
        cv::imshow("SmartDesk - Face Detection", display);

        if (hasFace) {
            stableFrameCount++;
        } else {
            stableFrameCount = 0;
        }

        if (stableFrameCount >= STABLE_FRAMES_REQUIRED) {
            cv::Mat alignedFace, liveFeature;
            recognizer->alignCrop(verifyFrame, faces.row(0), alignedFace);
            recognizer->feature(alignedFace, liveFeature);
            liveFeature = liveFeature.clone();

            // 1:N เทียบกับทุกคน เลือกคนที่คะแนนสูงสุด
            double score = -1.0;
            int bestStudent = -1;
            for (size_t i = 0; i < students.size(); i++) {
                double s = recognizer->match(students[i].embedding, liveFeature,
                                             cv::FaceRecognizerSF::FR_COSINE);
                if (s > score) { score = s; bestStudent = (int)i; }
            }
            verified = (bestStudent >= 0 && score > COSINE_THRESHOLD);

            if (verified) {
                // ผูกรอบสอบนี้กับคนที่ระบุได้ ส่วน re-verify จะใช้ค่าชุดนี้ต่อ
                STUDENT_ID      = students[bestStudent].id;
                storedName      = students[bestStudent].name;
                storedEmbedding = students[bestStudent].embedding.clone();

                std::cout << "[VERIFIED] " << storedName << " (" << STUDENT_ID << ") score=" << score << std::endl;
                logEvent(db, STUDENT_ID, "identity_verified", 0,
                         "ยืนยันตัวตนสำเร็จ score=" + std::to_string(score));
            } else {
                storedName = "ไม่รู้จัก";
                std::cout << "[UNKNOWN] ไม่พบบุคคลนี้ในระบบ คะแนนสูงสุด=" << score
                          << " - ล็อกการสอบ" << std::endl;
                logEvent(db, STUDENT_ID, "identity_mismatch", 5,
                         "ไม่พบบุคคลนี้ในระบบ คะแนนสูงสุด=" + std::to_string(score));

                 cv::imwrite(MISMATCH_PHOTO_PATH, verifyFrame);   // ← เพิ่มบรรทัดนี้

    // ล็อกหน้าจอสอบ ...
                 bool examLocked = true;
                  while (true) {
                cv::Mat lockFrame = verifyFrame.clone();
                cv::putText(lockFrame, "EXAM LOCKED - IDENTITY MISMATCH",
                    cv::Point(30, 60), cv::FONT_HERSHEY_SIMPLEX, 0.9,
                    cv::Scalar(0, 0, 255), 2);
                cv::imshow("SmartDesk - Face Detection", lockFrame);

                exportStatusJson(db, STATUS_JSON_PATH, 0, 0.0, false,
                  false, false, storedName, false, true, score);// ฟังก์ชันใหม่ หรือ export ปกติ + flag

            if (cv::waitKey(500) == 'q') break; // อาจารย์กด q เพื่อปลดล็อก/จบ
    }

    cap.release();
    cv::destroyAllWindows();
    sqlite3_close(db);
    return -1;
}
        }

        if (cv::waitKey(1) == 'q') {
            cap.release();
            cv::destroyAllWindows();
            sqlite3_close(db);
            return 0;
        }
    }

    // ===== กติกาที่ 1: ไม่พบใบหน้านานเกินกำหนด =====
    auto lastFaceSeenTime = std::chrono::steady_clock::now();
    const double NO_FACE_THRESHOLD_SECONDS = 5.0;
    bool noFaceAlertShown = false;

    // ===== กติกาที่ 2: พบมากกว่า 1 ใบหน้า =====
    bool multiFaceAlertShown = false;

    // ===== กติกาที่ 3: หันหน้า/ความมั่นใจต่ำนานผิดปกติ =====
    auto lowConfidenceStartTime = std::chrono::steady_clock::now();
    bool isLowConfidence = false;
    bool lowConfAlertShown = false;
    const double LOW_CONF_DURATION_SECONDS = 5.0;

    // ----- แก้ปัญหากรอบสีส้มกะพริบ: smoothing + hysteresis -----
    // แทนที่จะใช้ LOW_CONF_THRESHOLD ค่าเดียวตัดสินใจทันทีทุกเฟรม (ทำให้กะพริบ)
    // ใช้ค่าเฉลี่ยย้อนหลัง + threshold คนละค่าตอนเข้า/ออกสถานะแทน
    std::deque<float> confHistory;
    const int SMOOTH_WINDOW = 5;         // เฉลี่ยย้อนหลัง 5 เฟรม
    // หน้าตรงกับโมเดลนี้ปกติ confidence จะสูงมาก (~0.95-0.99)
    // เลยต้องตั้ง threshold ไว้ใกล้ๆ ค่านั้น ถึงจะจับการหันเล็กน้อยได้ทัน
    const double TURN_RATIO_ENTER = 0.652; // ต่ำกว่านี้ = เริ่มถือว่าหันข้าง (ลองปรับตามจริง)
    const double TURN_RATIO_EXIT  = 0.857; // สูงกว่านี้ = กลับมาหน้าตรง
    bool showOrangeBox = false;          // สถานะกรอบสี ณ ปัจจุบัน (หลัง hysteresis)

    cv::Mat frame;
    auto lastReverifyTime = std::chrono::steady_clock::now();
    const double REVERIFY_INTERVAL_SECONDS = 30.0; // เช็คตัวตนซ้ำทุก 30 วิ
    while (true) {
        cap >> frame;
        
        if (frame.empty()) break;

        cv::Mat blob = cv::dnn::blobFromImage(
            frame, 1.0, cv::Size(300, 300),
            cv::Scalar(104.0, 177.0, 123.0), false, false
        );
        net.setInput(blob);
        cv::Mat detections = net.forward();

        cv::Mat detMat(detections.size[2], detections.size[3], CV_32F, detections.ptr<float>());

        int faceCount = 0;
        float maxConfidence = 0.0f;
        struct FaceBox { int x1, y1, x2, y2; float confidence; };
        std::vector<FaceBox> faceBoxes;

        // รอบแรก: หาใบหน้าทั้งหมดก่อน ยังไม่วาดกรอบ
        for (int i = 0; i < detMat.rows; i++) {
            float confidence = detMat.at<float>(i, 2);
            if (confidence > 0.5) {
                int x1 = static_cast<int>(detMat.at<float>(i, 3) * frame.cols);
                int y1 = static_cast<int>(detMat.at<float>(i, 4) * frame.rows);
                int x2 = static_cast<int>(detMat.at<float>(i, 5) * frame.cols);
                int y2 = static_cast<int>(detMat.at<float>(i, 6) * frame.rows);

                faceBoxes.push_back({x1, y1, x2, y2, confidence});
                faceCount++;
                if (confidence > maxConfidence) maxConfidence = confidence;
            }
        }

        // ----- smoothing: เฉลี่ย maxConfidence ย้อนหลัง SMOOTH_WINDOW เฟรม -----
        // (เฟรมที่ไม่เจอหน้าเลย ไม่เอาเข้ามาเฉลี่ย กันค่าดึงลงผิดปกติ)
        double smoothedConf = maxConfidence;
        if (faceCount > 0) {
            confHistory.push_back(maxConfidence);
            if (confHistory.size() > SMOOTH_WINDOW) confHistory.pop_front();
            double sum = 0.0;
            for (float c : confHistory) sum += c;
            smoothedConf = sum / confHistory.size();
        }
                // ----- ตรวจมุมหันหน้าด้วย YuNet landmarks (ไม่ขึ้นกับแสง ต่างจาก confidence ของ SSD) -----
        double turnRatio = 1.0; // ค่าเริ่มต้น = ถือว่าหน้าตรง ถ้าตรวจไม่ได้
        int bestIdx = -1;// ค่าเริ่มต้น = ถือว่าหน้าตรง ถ้าตรวจไม่ได้
        cv::Mat yunetFaces;
        detector->detect(frame, yunetFaces);
        if (yunetFaces.rows > 0) {
            // เลือกหน้าที่ใหญ่ที่สุด (พื้นที่กรอบมากสุด) เผื่อมีหลายหน้าในเฟรม
            bestIdx = 0;
            float bestArea = 0.0f;
            for (int i = 0; i < yunetFaces.rows; i++) {
                float w = yunetFaces.at<float>(i, 2);
                float h = yunetFaces.at<float>(i, 3);
                if (w * h > bestArea) { bestArea = w * h; bestIdx = i; }
            }
            float rightEyeX = yunetFaces.at<float>(bestIdx, 4);
            float rightEyeY = yunetFaces.at<float>(bestIdx, 5);
            float leftEyeX  = yunetFaces.at<float>(bestIdx, 6);
            float leftEyeY  = yunetFaces.at<float>(bestIdx, 7);
            float noseX     = yunetFaces.at<float>(bestIdx, 8);
            float noseY     = yunetFaces.at<float>(bestIdx, 9);

            double distToRightEye = std::sqrt(std::pow(noseX - rightEyeX, 2) + std::pow(noseY - rightEyeY, 2));
            double distToLeftEye  = std::sqrt(std::pow(noseX - leftEyeX, 2) + std::pow(noseY - leftEyeY, 2));
            double minDist = std::min(distToRightEye, distToLeftEye);
            double maxDist = std::max(distToRightEye, distToLeftEye);
            turnRatio = (maxDist > 0.0) ? (minDist / maxDist) : 1.0; // 1.0 = หน้าตรง, ใกล้ 0 = หันข้างมาก
        } else if (faceCount > 0) {
            // SSD ยังเจอหน้า แต่ YuNet จับ landmark ไม่ได้ = หันข้างเยอะจนหา landmark ไม่เจอ
            turnRatio = 0.0;
        }
        // ----- hysteresis: threshold คนละค่าตอนเข้า/ออกสถานะ กันกรอบกะพริบ -----
            if (!showOrangeBox && turnRatio < TURN_RATIO_ENTER) {
            showOrangeBox = true;
        } else if (showOrangeBox && turnRatio > TURN_RATIO_EXIT) {
            showOrangeBox = false;
        }
        // ถ้าอยู่ระหว่าง CONF_ENTER_LOW กับ CONF_EXIT_LOW จะคงสถานะเดิมไว้ ไม่สลับไปมา

        // รอบสอง: วาดกรอบตามสถานะที่ผ่าน smoothing + hysteresis แล้ว
        for (const auto& fb : faceBoxes) {
            cv::Scalar boxColor = showOrangeBox
                ? cv::Scalar(0, 165, 255)   // สีส้ม = ความมั่นใจต่ำ (สงสัยหันข้าง)
                : cv::Scalar(0, 255, 0);    // สีเขียว = ปกติ

            cv::rectangle(frame, cv::Point(fb.x1, fb.y1), cv::Point(fb.x2, fb.y2), boxColor, 2);
        }
            // ===== Re-verify: เช็คตัวตนซ้ำทุก REVERIFY_INTERVAL_SECONDS วินาที กันการสลับตัว =====
        auto nowReverify = std::chrono::steady_clock::now();
        double sinceReverify = std::chrono::duration<double>(nowReverify - lastReverifyTime).count();
        if (sinceReverify >= REVERIFY_INTERVAL_SECONDS && faceCount > 0) {
             lastReverifyTime = nowReverify;

    cv::Mat reAligned, reFeature;
    recognizer->alignCrop(frame, yunetFaces.row(bestIdx), reAligned);
    recognizer->feature(reAligned, reFeature);
    reFeature = reFeature.clone();

    double reScore = recognizer->match(storedEmbedding, reFeature, cv::FaceRecognizerSF::FR_COSINE);
    if (reScore <= COSINE_THRESHOLD) {
        std::cout << "[RE-VERIFY MISMATCH] score=" << reScore << std::endl;
        logEvent(db, STUDENT_ID, "identity_mismatch", 5,
            "ตรวจพบการสลับตัวระหว่างสอบ score=" + std::to_string(reScore));
            cv::imwrite(MISMATCH_PHOTO_PATH, frame);
        while (true) {
            cv::Mat lockFrame = frame.clone();
            cv::putText(lockFrame, "EXAM LOCKED - IDENTITY MISMATCH",
                        cv::Point(30, 60), cv::FONT_HERSHEY_SIMPLEX, 0.9,
                        cv::Scalar(0, 0, 255), 2);
            cv::imshow("SmartDesk - Face Detection", lockFrame);
            exportStatusJson(db, STATUS_JSON_PATH, 0, 0.0, false,
                              false, false, storedName, false, true, reScore);
            if (cv::waitKey(500) == 'q') break;
        }
        cap.release();
        cv::destroyAllWindows();
        sqlite3_close(db);
        return -1;
    }
}
        // ===== เช็คกติกาที่ 1: ไม่พบใบหน้า =====
        if (faceCount > 0) {
            lastFaceSeenTime = std::chrono::steady_clock::now();
            noFaceAlertShown = false;
        } else {
            auto now = std::chrono::steady_clock::now();
            double elapsedSeconds = std::chrono::duration<double>(now - lastFaceSeenTime).count();
            if (elapsedSeconds >= NO_FACE_THRESHOLD_SECONDS && !noFaceAlertShown) {
                std::cout << "[แจ้งเตือน] ไม่พบใบหน้าเกิน " << NO_FACE_THRESHOLD_SECONDS << " วินาที!" << std::endl;
                logEvent(db, STUDENT_ID, "no_face", 2,
                         "ไม่พบใบหน้าเกิน " + std::to_string((int)NO_FACE_THRESHOLD_SECONDS) + " วินาที");
                noFaceAlertShown = true;
            }
        }

        // ===== เช็คกติกาที่ 2: พบมากกว่า 1 ใบหน้า =====
        if (faceCount > 1) {
            if (!multiFaceAlertShown) {
                std::cout << "[แจ้งเตือน] พบใบหน้ามากกว่า 1 คน! จำนวน: " << faceCount << std::endl;
                logEvent(db, STUDENT_ID, "multiple_faces", 3,
                         "พบใบหน้า " + std::to_string(faceCount) + " คน");
                multiFaceAlertShown = true;
            }
        } else {
            multiFaceAlertShown = false;
        }

        // ===== เช็คกติกาที่ 3: หันหน้าออกจากกล้องนาน (ใช้สถานะหลัง smoothing+hysteresis) =====
        if (faceCount > 0 && showOrangeBox) {
            if (!isLowConfidence) {
                lowConfidenceStartTime = std::chrono::steady_clock::now();
                isLowConfidence = true;
                lowConfAlertShown = false;
            }
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - lowConfidenceStartTime).count();
            if (elapsed >= LOW_CONF_DURATION_SECONDS && !lowConfAlertShown) {
                std::cout << "[แจ้งเตือน] หันหน้าออกจากกล้องเกิน " << LOW_CONF_DURATION_SECONDS
                          << " วินาที! (ความมั่นใจเฉลี่ย: " << smoothedConf << ")" << std::endl;
                logEvent(db, STUDENT_ID, "turned_face", 2,
                         "หันหน้าออกจากกล้องเกิน " + std::to_string((int)LOW_CONF_DURATION_SECONDS) +
                         " วินาที (confidence เฉลี่ย " + std::to_string(smoothedConf) + ")");
                lowConfAlertShown = true;
            }
        } else {
            isLowConfidence = false;
        }

        // ===== Phase 3: export status.json ทุก JSON_EXPORT_INTERVAL_SECONDS วินาที =====
        {
            auto now = std::chrono::steady_clock::now();
            double sinceLastExport = std::chrono::duration<double>(now - lastJsonExportTime).count();
            if (sinceLastExport >= JSON_EXPORT_INTERVAL_SECONDS) {
                exportStatusJson(db, STATUS_JSON_PATH, faceCount, smoothedConf, showOrangeBox,
                lowConfAlertShown, noFaceAlertShown, storedName, true);
                lastJsonExportTime = now;
            }
        }

        // แสดงสถานะบนหน้าจอ
        std::string statusText1 = "Faces: " + std::to_string(faceCount) +
                           " | Conf: " + std::to_string(maxConfidence) +
                           " | Smoothed: " + std::to_string(smoothedConf);
        std::string statusText2 = "TurnRatio: " + std::to_string(turnRatio) +
                           " | Orange: " + std::string(showOrangeBox ? "YES" : "no");
        cv::putText(frame, statusText1, cv::Point(10, 30),
            cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 255, 0), 2);
        cv::putText(frame, statusText2, cv::Point(10, 60),
            cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 255, 255), 2); // สีเหลือง แยกจากบรรทัดแรกชัดๆ

        cv::imshow("SmartDesk - Face Detection", frame);
        int key = cv::waitKey(1) & 0xFF;
    if (key == 'q' || key == 'Q' || key == 27) break; // 27 = ESC เผื่อกด Q ไม่ติดใช้ ESC แทนได้
    if (cv::getWindowProperty("SmartDesk - Face Detection", cv::WND_PROP_VISIBLE) < 1) break;
    }

    cap.release();
    cv::destroyAllWindows();
    sqlite3_close(db);
    return 0;
}