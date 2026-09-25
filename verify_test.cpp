// ============================================================
// SmartDesk - verify_test.cpp
// โปรแกรมทดสอบ Face Verification (รันแยกจาก enroll_student.exe / test_camera.exe)
// ใช้ทดสอบว่าคนที่นั่งหน้ากล้องตอนนี้ ตรงกับ student_id ที่ลงทะเบียนไว้หรือไม่
//
// วิธีทำงาน:
//   1. รับ student_id จากคีย์บอร์ด
//   2. ดึง embedding (string) ของ student_id นั้นจากตาราง students ใน SQLite
//   3. แปลง string กลับเป็น cv::Mat (1x128, CV_32F)
//   4. เปิดกล้อง หาใบหน้าด้วย YuNet -> alignCrop -> แปลงเป็นเวกเตอร์ด้วย SFace (เหมือน enroll)
//   5. เทียบเวกเตอร์ที่เก็บไว้ กับเวกเตอร์สด ด้วย FaceRecognizerSF::match (cosine similarity)
//   6. แสดงผล [Verified] หรือ [Mismatch] พร้อม score บนหน้าจอ
// ============================================================
#include <opencv2/opencv.hpp>
#include <opencv2/objdetect.hpp>
#include <sqlite3.h>
#include <iostream>
#include <sstream>
#include <windows.h>

const std::string DB_PATH = "C:/Users/Administrator/Desktop/Smartdesk/smartdesk.db";
const std::string YUNET_MODEL = "C:/Users/Administrator/Desktop/Smartdesk/face_detection_yunet_2023mar.onnx";
const std::string SFACE_MODEL = "C:/Users/Administrator/Desktop/Smartdesk/face_recognition_sface_2021dec.onnx";

// threshold มาตรฐานของ SFace สำหรับ cosine similarity (OpenCV Zoo แนะนำ ~0.363)
const double COSINE_THRESHOLD = 0.363;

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

int main() {
    SetConsoleOutputCP(CP_UTF8);

    // ===== 1. รับ student_id ที่จะ verify =====
    std::string studentId;
    std::cout << "=== SmartDesk - ทดสอบ Face Verification ===" << std::endl;
    std::cout << "รหัสนักศึกษาที่จะตรวจสอบ: ";
    std::getline(std::cin, studentId);

    if (studentId.empty()) {
        std::cerr << "รหัสนักศึกษาห้ามว่าง" << std::endl;
        return -1;
    }

    // ===== 2. เปิดฐานข้อมูล + ดึง embedding ที่ลงทะเบียนไว้ =====
    sqlite3* db = nullptr;
    if (sqlite3_open(DB_PATH.c_str(), &db) != SQLITE_OK) {
        std::cerr << "เปิดฐานข้อมูลไม่ได้: " << sqlite3_errmsg(db) << std::endl;
        return -1;
    }

    cv::Mat storedEmbedding;
    std::string storedName;
    if (!loadStudentEmbedding(db, studentId, storedEmbedding, storedName)) {
        std::cerr << "ไม่พบข้อมูลนักศึกษารหัส " << studentId << " กรุณาลงทะเบียนก่อน (enroll_student.exe)" << std::endl;
        sqlite3_close(db);
        return -1;
    }
    std::cout << "พบข้อมูล: " << storedName << " (" << studentId << ") - กำลังเปิดกล้องเพื่อตรวจสอบ..." << std::endl;

    // ===== 3. โหลดโมเดล YuNet (detect) + SFace (recognize) =====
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

    // ===== 4. เปิดกล้อง =====
    cv::VideoCapture cap(1);
    if (!cap.isOpened()) {
        std::cerr << "เปิดกล้องไม่ได้" << std::endl;
        sqlite3_close(db);
        return -1;
    }

    cv::namedWindow("SmartDesk - Verify Face", cv::WINDOW_NORMAL);
    std::cout << "\nมองตรงกล้อง แล้วกด [SPACE] เพื่อตรวจสอบ หรือ [Q] เพื่อยกเลิก" << std::endl;

    detector->setInputSize(cv::Size((int)cap.get(cv::CAP_PROP_FRAME_WIDTH),
                                     (int)cap.get(cv::CAP_PROP_FRAME_HEIGHT)));

    cv::Mat frame;
    // เก็บผลลัพธ์ verify ล่าสุด เพื่อแสดงค้างบนจอหลังกด SPACE
    bool hasResult = false;
    bool lastVerified = false;
    double lastScore = 0.0;

    while (true) {
        cap >> frame;
        if (frame.empty()) break;

        cv::Mat faces;
        detector->detect(frame, faces);

        cv::Mat display = frame.clone();
        bool hasFace = (faces.rows == 1); // บังคับให้เจอ "พอดี 1 หน้า" เท่านั้นตอนตรวจสอบ

        if (faces.rows > 0) {
            for (int i = 0; i < faces.rows; i++) {
                int x = (int)faces.at<float>(i, 0);
                int y = (int)faces.at<float>(i, 1);
                int w = (int)faces.at<float>(i, 2);
                int h = (int)faces.at<float>(i, 3);
                cv::Scalar color = hasFace ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255);
                cv::rectangle(display, cv::Rect(x, y, w, h), color, 2);
            }
        }

        std::string statusMsg = hasFace ? "พร้อมตรวจสอบ - กด SPACE"
                                         : "ต้องเห็นหน้าเดียวพอดีในกล้อง (เจอ: " + std::to_string(faces.rows) + ")";
        cv::putText(display, statusMsg, cv::Point(10, 30), cv::FONT_HERSHEY_SIMPLEX, 0.7,
                    hasFace ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);

        // แสดงผลลัพธ์ verify ล่าสุด (ถ้ามี) ค้างไว้บรรทัดถัดไป
        if (hasResult) {
            std::ostringstream resultMsg;
            resultMsg << (lastVerified ? "[VERIFIED] " : "[MISMATCH] ")
                       << storedName << " score=" << lastScore;
            cv::putText(display, resultMsg.str(), cv::Point(10, 60), cv::FONT_HERSHEY_SIMPLEX, 0.7,
                        lastVerified ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);
        }

        cv::imshow("SmartDesk - Verify Face", display);
        int key = cv::waitKey(1);

        if (key == 'q' || key == 'Q') {
            std::cout << "ยกเลิกการตรวจสอบ" << std::endl;
            break;
        }

        if (key == ' ' && hasFace) {
            // ----- ตัดหน้าให้ตรงมุม (align) แล้วแปลงเป็นเวกเตอร์ เหมือนตอน enroll -----
            cv::Mat alignedFace, liveFeature;
            recognizer->alignCrop(frame, faces.row(0), alignedFace);
            recognizer->feature(alignedFace, liveFeature);
            liveFeature = liveFeature.clone(); // feature() คืนค่าแบบ reference ภายใน ต้อง clone ก่อนใช้ต่อ

            // ----- เทียบกับ embedding ที่เก็บไว้ตอน enroll -----
            double score = recognizer->match(storedEmbedding, liveFeature, cv::FaceRecognizerSF::FR_COSINE);
            bool verified = (score > COSINE_THRESHOLD);

            hasResult = true;
            lastVerified = verified;
            lastScore = score;

            std::cout << (verified ? "[VERIFIED] " : "[MISMATCH] ")
                      << storedName << " (" << studentId << ") "
                      << "cosine score = " << score
                      << " (threshold = " << COSINE_THRESHOLD << ")" << std::endl;
        }
    }

    cap.release();
    cv::destroyAllWindows();
    sqlite3_close(db);
    return 0;
}