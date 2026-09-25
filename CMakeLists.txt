cmake_minimum_required(VERSION 3.10)
project(SmartDeskTest)

find_package(OpenCV REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)

add_executable(test_camera test_camera.cpp)
target_link_libraries(test_camera ${OpenCV_LIBS} unofficial::sqlite3::sqlite3)

add_executable(enroll_student enroll_student.cpp)
target_link_libraries(enroll_student ${OpenCV_LIBS} unofficial::sqlite3::sqlite3)

add_executable(verify_test verify_test.cpp)
target_link_libraries(verify_test PRIVATE ${OpenCV_LIBS} unofficial::sqlite3::sqlite3)