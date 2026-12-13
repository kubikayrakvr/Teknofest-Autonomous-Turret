#include <thread>
#include "qt_app.cpp"

int main(int argc, char* argv[]) {
    std::thread guiThread(QRun, argc, argv);

    guiThread.join();
    return 0;
}