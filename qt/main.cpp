#include <iostream>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <sys/stat.h>  // Added for fstat
#include <nlohmann/json.hpp>

#include <QApplication>
#include <QMainWindow>
#include <QTimer>
#include <QPainter>
#include <QColor>
#include <QWidget>
#include <QVBoxLayout>
#include <QLabel>
#include <QImage>
#include <QPixmap>
#include <mutex>
#include <vector>
#include <semaphore.h>
#include <fcntl.h>

using json = nlohmann::json;

inline void posixClose(int fd) {
    ::close(fd);
}

struct BalloonData {
    int id;
    std::string color;
    int x1, y1, x2, y2;
};

class BalloonTracker : public QMainWindow {
    Q_OBJECT

public:
    BalloonTracker(QWidget *parent = nullptr)
        : QMainWindow(parent),
          fdBalloon(-1), ptrBalloon(nullptr),
          fdImage(-1), ptrImage(nullptr),
          imageSize(0)
    {
        setWindowTitle("Balloon Tracker");

        auto *central = new QWidget(this);
        auto *lay = new QVBoxLayout(central);

        statusLabel = new QLabel("Initializing...", this);
        lay->addWidget(statusLabel);

        videoLabel = new QLabel(this);
        videoLabel->setFixedSize(640, 480);
        videoLabel->setAlignment(Qt::AlignCenter);
        lay->addWidget(videoLabel);

        setCentralWidget(central);

        initializeBalloonMemory();
        initializeImageMemory();

        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &BalloonTracker::readSharedMemory);
        timer->start(16);

        auto *paintTimer = new QTimer(this);
        connect(paintTimer, &QTimer::timeout, this, QOverload<>::of(&BalloonTracker::update));
        paintTimer->start(33);
    }

    ~BalloonTracker() {
        if (semImage) sem_close(semImage);
        cleanupBalloonMemory();
        cleanupImageMemory();
    }

protected:
    void paintEvent(QPaintEvent* /*ev*/) override {
        QMainWindow::paintEvent(nullptr);
        if (currentFrame.isNull()) return;

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        // Draw frame
        QPoint pos = videoLabel->mapTo(this, QPoint(0,0));
        
        // Fixed: Get the pixmap as a reference instead of a pointer
        const QPixmap& pixmap = *videoLabel->pixmap();
        p.drawPixmap(pos, pixmap);

        // Draw boxes
        int vw = videoLabel->width(), vh = videoLabel->height();
        std::lock_guard<std::mutex> lock(balloonMutex);
        for (auto &bd : balloons) {
            QColor qc(QString::fromStdString(bd.color));
            if (!qc.isValid()) qc = Qt::gray;

            int x1 = pos.x() + bd.x1 * vw / 640;
            int y1 = pos.y() + bd.y1 * vh / 480;
            int x2 = pos.x() + bd.x2 * vw / 640;
            int y2 = pos.y() + bd.y2 * vh / 480;

            p.setPen(QPen(qc, 2));
            p.drawRect(x1, y1, x2 - x1, y2 - y1);
            p.drawText(x1, y1 - 5, QString("ID: %1").arg(bd.id));
        }
    }

private slots:
    void readSharedMemory() {
        readBalloonData();
        readImageData();
    }

private:
    int fdBalloon;
    void* ptrBalloon;
    int fdImage;
    void* ptrImage;
    size_t imageSize;
    QLabel* statusLabel;
    QLabel* videoLabel;
    QImage currentFrame;
    std::vector<BalloonData> balloons;
    std::mutex balloonMutex;
    sem_t *semImage;  // Semaphore for image memory

    void initializeBalloonMemory() {
        fdBalloon = shm_open("BalloonTrackingData", O_RDONLY, 0666);
        if (fdBalloon < 0) {
            statusLabel->setText("Balloon shm_open failed");
            return;
        }
        
        ptrBalloon = mmap(nullptr, 4096, PROT_READ, MAP_SHARED, fdBalloon, 0);
        if (ptrBalloon == MAP_FAILED) {
            statusLabel->setText("Balloon mmap failed");
            posixClose(fdBalloon);
            fdBalloon = -1;
            return;
        }
    }

    void initializeImageMemory() {
        // Open semaphore (must match Python's name)
        semImage = sem_open("ProcessedImageData_sem", O_RDWR);
        if (semImage == SEM_FAILED) {
            statusLabel->setText("sem_open failed");
            return;
        }

        fdImage = shm_open("ProcessedImageData", O_RDONLY, 0666);
        if (fdImage < 0) {
            statusLabel->setText("shm_open failed");
            sem_close(semImage);
            return;
        }
        
        struct stat sb;
        if (fstat(fdImage, &sb) == -1) {
            statusLabel->setText("fstat failed");
            posixClose(fdImage);
            fdImage = -1;
            return;
        }
        imageSize = sb.st_size;
        
        ptrImage = mmap(nullptr, imageSize, PROT_READ, MAP_SHARED, fdImage, 0);
        if (ptrImage == MAP_FAILED) {
            statusLabel->setText("Image mmap failed");
            posixClose(fdImage);
            fdImage = -1;
            return;
        }
    }

    void cleanupBalloonMemory() {
        if (ptrBalloon && ptrBalloon != MAP_FAILED) {
            munmap(ptrBalloon, 4096);
        }
        if (fdBalloon >= 0) {
            posixClose(fdBalloon);
        }
    }

    void cleanupImageMemory() {
        if (ptrImage && ptrImage != MAP_FAILED) {
            munmap(ptrImage, imageSize);
        }
        if (fdImage >= 0) {
            posixClose(fdImage);
        }
    }

    void readBalloonData() {
        if (!ptrBalloon) return;
        
        uint32_t len = 0;
        memcpy(&len, ptrBalloon, sizeof(len));
        
        if (len > 0 && len < 4096-4) {
            char *jsrc = reinterpret_cast<char*>(ptrBalloon) + 4;
            std::string js(jsrc, len);
            
            try {
                auto j = json::parse(js);
                std::vector<BalloonData> tmp;
                
                if (j.contains("balloons")) {
                    for (auto &b : j["balloons"]) {
                        BalloonData bd;
                        bd.id = b["id"];
                        bd.color = b["color"];
                        bd.x1 = b["x1"];
                        bd.y1 = b["y1"];
                        bd.x2 = b["x2"];
                        bd.y2 = b["y2"];
                        tmp.push_back(bd);
                    }
                }
                
                {
                    std::lock_guard<std::mutex> lock(balloonMutex);
                    balloons = std::move(tmp);
                }
                
                statusLabel->setText(QString("Tracking %1 balloons").arg(balloons.size()));
            } catch(...) {
                statusLabel->setText("JSON parse error");
            }
        }
    }

    void readImageData() {
        if (!ptrImage || !semImage) return;

        // Lock semaphore
        if (sem_wait(semImage) == -1) {
            statusLabel->setText("sem_wait failed");
            return;
        }

        uint32_t frameSize = 0;
        memcpy(&frameSize, ptrImage, sizeof(frameSize));

        if (frameSize > 0 && frameSize < imageSize - sizeof(frameSize)) {
            const uchar* imageData = reinterpret_cast<const uchar*>(ptrImage) + sizeof(frameSize);
            
            // Load JPEG (skip if corrupted)
            if (currentFrame.loadFromData(imageData, frameSize, "JPEG")) {
                QPixmap pixmap = QPixmap::fromImage(currentFrame);
                videoLabel->setPixmap(pixmap.scaled(videoLabel->size(), Qt::KeepAspectRatio));
            } else {
                statusLabel->setText("JPEG decode failed");
            }
        }

        sem_post(semImage);  // Unlock
    }
};

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    BalloonTracker w;
    w.resize(900, 700);
    w.show();
    return app.exec();
}

#include "main.moc"