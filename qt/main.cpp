#include <iostream>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <sys/stat.h>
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
#include <QPaintEvent>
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
        lay->setContentsMargins(0, 0, 0, 0);  // Remove default margins
        lay->setAlignment(Qt::AlignTop | Qt::AlignLeft);  // Top-left alignment


        videoLabel = new QLabel(this);
        // Add label with stretch factor to push to top
        lay->addWidget(videoLabel, 0, Qt::AlignTop | Qt::AlignLeft);
        lay->addStretch();
        videoLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        videoLabel->setScaledContents(true);
        videoLabel->setFixedSize(1500, 720);
        // Alignment only affects content inside label
        videoLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft); 

        statusLabel = new QLabel("Initializing...", this);
        statusLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        lay->addWidget(statusLabel, 0, Qt::AlignBottom);

        setCentralWidget(central);

        initializeBalloonMemory();
        initializeImageMemory();

        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &BalloonTracker::readSharedMemory);
        timer->start(16);

        auto *paintTimer = new QTimer(this);
        connect(paintTimer, &QTimer::timeout, this, &BalloonTracker::updateDisplay);
        paintTimer->start(33);
    }

    ~BalloonTracker() {
        if (semImage) sem_close(semImage);
        cleanupBalloonMemory();
        cleanupImageMemory();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        QMainWindow::paintEvent(event);
        if (currentFrame.isNull()) return;

        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        // Draw frame
        QPoint pos = videoLabel->mapTo(this, QPoint(0,0));
        
        const QPixmap pixmap = videoLabel->pixmap();
        if (!pixmap.isNull()) {
            p.drawPixmap(pos, pixmap);
        }
    }

private slots:
    void readSharedMemory() {
        readImageData();
    }
    
    void updateDisplay() {
        update();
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
    sem_t *semImage; 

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
