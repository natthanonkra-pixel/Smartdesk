// ============================================================
// SmartDesk - enroll_student.cpp
// โปรแกรมลงทะเบียนใบหน้านักศึกษา (รันแยกจาก test_camera.exe)
// ใช้ครั้งเดียวต่อนักศึกษา 1 คน ก่อนเปิดสอบจริง
//
// วิธีทำงาน:
//   1. รับ student_id + name จากคีย์บอร์ด
//   2. เปิดกล้อง ให้นักศึกษามองตรงกล้อง
//   3. หาใบหน้าด้วย YuNet -> alignCrop -> แปลงเป็นเวกเตอร์ 128 มิติด้วย SFace
//   4. เก็บเวกเตอร์นี้ (เป็น string ตัวเลขคั่นด้วย comma) ลงตาราง students ใน SQLite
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

// ===== แปลง cv::Mat (1xN, CV_32F) เป็น string ตัวเลขคั่นด้วย comma เพื่อเก็บลง SQLite =====
std::string embeddingToString(const cv::Mat& embedding) {
    std::ostringstream oss;
    for (int i = 0; i < embedding.cols; i++) {
        if (i > 0) oss << ",";
        oss << embedding.at<float>(0, i);
    }
    return oss.str();
}

int main() {
    SetConsoleOutputCP(CP_UTF8);

    // ===== 1. รับข้อมูลนักศึกษา =====
    std::string studentId, studentName;
    std::cout << "=== SmartDesk - ลงทะเบียนใบหน้านักศึกษา ===" << std::endl;
    std::cout << "รหัสนักศึกษา: ";
    std::getline(std::cin, studentId);
    std::cout << "ชื่อ-นามสกุล: ";
    std::getline(std::cin, studentName);

    if (studentId.empty()) {
        std::cerr << "รหัสนักศึกษาห้ามว่าง" << std::endl;
        return -1;
    }

    // ===== 2. เปิดฐานข้อมูล + สร้างตาราง students ถ้ายังไม่มี =====
    sqlite3* db = nullptr;
    if (sqlite3_open(DB_PATH.c_str(), &db) != SQLITE_OK) {
        std::cerr << "เปิดฐานข้อมูลไม่ได้: " << sqlite3_errmsg(db) << std::endl;
        return -1;
    }

    const char* createTableSql =
        "CREATE TABLE IF NOT EXISTS students ("
        "student_id TEXT PRIMARY KEY,"
        "name TEXT,"
        "embedding TEXT"
        ");";
    char* errMsg = nullptr;
    if (sqlite3_exec(db, createTableSql, nullptr, nullptr, &errMsg) != SQLITE_OK) {
        std::cerr << "สร้างตาราง students ไม่ได้: " << errMsg << std::endl;
        sqlite3_free(errMsg);
        sqlite3_close(db);
        return -1;
    }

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
    cv::VideoCapture cap(0);
    if (!cap.isOpened()) {
        std::cerr << "เปิดกล้องไม่ได้" << std::endl;
        sqlite3_close(db);
        return -1;
    }

    cv::namedWindow("SmartDesk - Enroll Face", cv::WINDOW_NORMAL);
    std::cout << "\nมองตรงกล้อง แล้วกด [SPACE] เพื่อถ่ายและบันทึก หรือ [Q] เพื่อยกเลิก" << std::endl;

    detector->setInputSize(cv::Size((int)cap.get(cv::CAP_PROP_FRAME_WIDTH),
                                     (int)cap.get(cv::CAP_PROP_FRAME_HEIGHT)));

    cv::Mat frame;
    while (true) {
        cap >> frame;
        if (frame.empty()) break;

        cv::Mat faces;
        detector->detect(frame, faces);

        cv::Mat display = frame.clone();
        bool hasFace = (faces.rows == 1); // บังคับให้เจอ "พอดี 1 หน้า" เท่านั้นตอนลงทะเบียน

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

        std::string msg = hasFace ? "พร้อมบันทึก - กด SPACE"
                                   : "ต้องเห็นหน้าเดียวพอดีในกล้อง (เจอ: " + std::to_string(faces.rows) + ")";
        cv::putText(display, msg, cv::Point(10, 30), cv::FONT_HERSHEY_SIMPLEX, 0.7,
                    hasFace ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);

        cv::imshow("SmartDesk - Enroll Face", display);
        int key = cv::waitKey(1);

        if (key == 'q' || key == 'Q') {
            std::cout << "ยกเลิกการลงทะเบียน" << std::endl;
            cap.release();
            cv::destroyAllWindows();
            sqlite3_close(db);
            return 0;
        }

        if (key == ' ' && hasFace) {
            // ----- ตัดหน้าให้ตรงมุม (align) แล้วแปลงเป็นเวกเตอร์ -----
            cv::Mat alignedFace, faceFeature;
            recognizer->alignCrop(frame, faces.row(0), alignedFace);
            recognizer->feature(alignedFace, faceFeature);
            faceFeature = faceFeature.clone(); // feature() คืนค่าแบบ reference ภายใน ต้อง clone ก่อนใช้ต่อ

            std::string embeddingStr = embeddingToString(faceFeature);

            // ----- insert หรือ update ถ้ามี student_id นี้อยู่แล้ว -----
            const char* sql = "INSERT INTO students (student_id, name, embedding) VALUES (?, ?, ?) "
                               "ON CONFLICT(student_id) DO UPDATE SET name = excluded.name, embedding = excluded.embedding;";
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
                std::cerr << "[DB Error] prepare ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
                continue;
            }
            sqlite3_bind_text(stmt, 1, studentId.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 2, studentName.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 3, embeddingStr.c_str(), -1, SQLITE_TRANSIENT);

            if (sqlite3_step(stmt) != SQLITE_DONE) {
                std::cerr << "[DB Error] insert ล้มเหลว: " << sqlite3_errmsg(db) << std::endl;
            } else {
                std::cout << "ลงทะเบียน " << studentId << " (" << studentName << ") สำเร็จ!" << std::endl;
            }
            sqlite3_finalize(stmt);
            break;
        }
    }

    cap.release();
    cv::destroyAllWindows();
    sqlite3_close(db);
    return 0;
}   