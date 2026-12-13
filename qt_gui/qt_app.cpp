#include <QApplication>
#include <QMainWindow>
#include <QTimer>
#include <QPainter>
#include <QColor>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QImage>
#include <QPixmap>
#include <QPaintEvent>
#include <QPushButton>
#include <QMessageBox>
#include <QTextEdit>
#include <QDialog>
#include <QFont>
#include <QIcon>
#include <QFileDialog>
#include <QGroupBox>
#include <QFrame>

// System headers for shared memory
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <semaphore.h>

// JSON library
#include <nlohmann/json.hpp>
using json = nlohmann::json;

inline void posixClose(int fd) {
    ::close(fd);
}

class BalloonTracker : public QMainWindow {
Q_OBJECT

public:
    BalloonTracker(QWidget *parent = nullptr)
    : QMainWindow(parent),
      fdBalloon(-1), ptrBalloon(nullptr),
      fdImage(-1), ptrImage(nullptr),
      imageSize(0)
    {
        // Window setup
        setWindowTitle("SKYSIS Air Defence");
        resize(1600, 900);

        // Central widget and main layout
        QWidget *centralWidget = new QWidget(this);
        QVBoxLayout *mainLayout = new QVBoxLayout(centralWidget);
        mainLayout->setContentsMargins(10, 10, 10, 10);
        mainLayout->setSpacing(15);

        // ======================
        // Video Display Section
        // ======================
        QFrame *videoFrame = new QFrame(this);
        videoFrame->setFrameShape(QFrame::StyledPanel);
        videoFrame->setLineWidth(2);
        videoFrame->setStyleSheet("QFrame { border: 2px solid #333; background-color: black; }");
        QVBoxLayout *videoLayout = new QVBoxLayout(videoFrame);
        videoLayout->setContentsMargins(0, 0, 0, 0);
        
        videoLabel = new QLabel(this);
        videoLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        videoLabel->setAlignment(Qt::AlignCenter);
        videoLabel->setMinimumSize(800, 600);
        videoLabel->setStyleSheet("QLabel { background-color: black; }");
        videoLayout->addWidget(videoLabel);
        
        mainLayout->addWidget(videoFrame, 1);

        // ======================
        // Control Panel Section
        // ======================
        
        // Mode Selection Group Box
        QGroupBox *modeGroupBox = new QGroupBox("Operation Mode", this);
        modeGroupBox->setStyleSheet(
            "QGroupBox {"
            "  border: 2px solid #444;"
            "  border-radius: 5px;"
            "  margin-top: 8px;"
            "  padding-top: 16px;"
            "  background-color: #2A2A2A;"
            "}"
            "QGroupBox::title {"
            "  subcontrol-origin: margin;"
            "  subcontrol-position: top center;"
            "  color: white;"
            "  background-color: #444;"
            "  padding: 3px 10px;"
            "  border-radius: 3px;"
            "}"
        );
        
        QHBoxLayout *modeLayout = new QHBoxLayout(modeGroupBox);
        modeLayout->setSpacing(10);
        
        modeTrackBtn = createStyledButton("TRACK MODE", "#4CAF50", 150);
        modeAutomaticBtn = createStyledButton("AUTOMATIC MODE", "#2196F3", 150);
        modeManualBtn = createStyledButton("MANUAL MODE", "#FF9800", 150);
        
        modeLayout->addStretch();
        modeLayout->addWidget(modeTrackBtn);
        modeLayout->addWidget(modeAutomaticBtn);
        modeLayout->addWidget(modeManualBtn);
        modeLayout->addStretch();
        
        // Action Buttons Group Box
        QGroupBox *actionGroupBox = new QGroupBox("System Actions", this);
        actionGroupBox->setStyleSheet(
            "QGroupBox {"
            "  border: 2px solid #444;"
            "  border-radius: 5px;"
            "  margin-top: 8px;"
            "  padding-top: 16px;"
            "  background-color: #2A2A2A;"
            "}"
            "QGroupBox::title {"
            "  subcontrol-origin: margin;"
            "  subcontrol-position: top center;"
            "  color: white;"
            "  background-color: #444;"
            "  padding: 3px 10px;"
            "  border-radius: 3px;"
            "}"
        );
        
        QHBoxLayout *actionLayout = new QHBoxLayout(actionGroupBox);
        actionLayout->setSpacing(10);
        
        engagementBtn = createStyledButton("ENGAGEMENT", "#9C27B0", 120);
        balloonDataBtn = createStyledButton("BALLOON DATA", "#607D8B", 120);
        resetBtn = createStyledButton("RESET", "#F44336", 120);
        captureBtn = createStyledButton("CAPTURE FRAME", "#009688", 120);
        recordBtn = createStyledButton("● RECORD", "#D32F2F", 120);
        settingsBtn = createIconButton("⚙", "#795548", 40);
        
        actionLayout->addStretch();
        actionLayout->addWidget(engagementBtn);
        actionLayout->addWidget(balloonDataBtn);
        actionLayout->addWidget(resetBtn);
        actionLayout->addWidget(captureBtn);
        actionLayout->addWidget(recordBtn);
        actionLayout->addWidget(settingsBtn);
        actionLayout->addStretch();

        // Controls Group Box
        QGroupBox *controlGroupBox = new QGroupBox("Manual Controls", this);
        controlGroupBox->setStyleSheet(
            "QGroupBox {"
            "  border: 2px solid #444;"
            "  border-radius: 5px;"
            "  margin-top: 8px;"
            "  padding-top: 16px;"
            "  background-color: #2A2A2A;"
            "}"
            "QGroupBox::title {"
            "  subcontrol-origin: margin;"
            "  subcontrol-position: top center;"
            "  color: white;"
            "  background-color: #444;"
            "  padding: 3px 10px;"
            "  border-radius: 3px;"
            "}"
        );
        
        QHBoxLayout *joystickLayout = new QHBoxLayout(controlGroupBox);
        joystickLayout->setSpacing(100);
        
        upBtn = createIconButton("▲", "#333333", 50);
        downBtn = createIconButton("▼", "#333333", 50);
        leftBtn = createIconButton("◄", "#333333", 50);
        rightBtn = createIconButton("►", "#333333", 50);
        emergencyStopBtn = createStyledButton("EMERGENCY STOP", "#D32F2F", 200, 40, true);
        
        QVBoxLayout *vertLayout = new QVBoxLayout();
        vertLayout->setSpacing(5);
        vertLayout->addWidget(upBtn, 0, Qt::AlignHCenter);
        
        QHBoxLayout *horzLayout = new QHBoxLayout();
        horzLayout->setSpacing(30); // THIS controls space between ◄ and ►
        horzLayout->addWidget(leftBtn);
        horzLayout->addWidget(rightBtn);
        
        vertLayout->addLayout(horzLayout);
        vertLayout->addWidget(downBtn, 0, Qt::AlignHCenter);
        
        joystickLayout->addStretch();
        joystickLayout->addLayout(vertLayout);
        joystickLayout->addWidget(emergencyStopBtn);
        joystickLayout->addStretch();

        // Add all control sections to main layout
        mainLayout->addWidget(modeGroupBox);
        mainLayout->addWidget(actionGroupBox);
        mainLayout->addWidget(controlGroupBox);

        // ======================
        // Status Bar Section
        // ======================
        statusLabel = new QLabel("System Initializing...", this);
        statusLabel->setAlignment(Qt::AlignCenter);
        statusLabel->setStyleSheet(
            "QLabel {"
            "  background-color: #333;"
            "  color: white;"
            "  padding: 8px;"
            "  border-radius: 4px;"
            "  font-weight: bold;"
            "}"
        );
        mainLayout->addWidget(statusLabel);

        setCentralWidget(centralWidget);

        // Initialize shared memory
        initializeBalloonMemory();
        initializeImageMemory();

        // Setup timers
        setupTimers();

        // Connect all buttons
        connectButtons();
    }

    ~BalloonTracker() {
        // Cleanup resources
        if (semImage) sem_close(semImage);
        cleanupBalloonMemory();
        cleanupImageMemory();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        QMainWindow::paintEvent(event);
        if (currentFrame.isNull()) return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        
        // Draw frame with border
        QRect frameRect = videoLabel->frameRect();
        frameRect.moveTopLeft(videoLabel->pos());
        
        painter.setPen(QPen(Qt::gray, 2));
        painter.drawRect(frameRect.adjusted(-1, -1, 1, 1));
    }

private slots:
    void readSharedMemory() {
        readImageData();
        readBalloonData(); // Added periodic reading of balloon data
    }

    void updateDisplay() {
        update();
    }

    // Mode buttons
    void setTrackingMode() { updateStatus("Tracking Mode Activated"); }
    void setAutomaticMode() { updateStatus("Automatic Mode Activated"); }
    void setManualMode() { updateStatus("Manual Control Mode Activated"); }

    // Action buttons
    void getEngagementInput() { updateStatus("Attempting To Take Engagement Input"); }

    void showBalloonData() {
        displayBalloonData();
    }

    void resetApplication() {
        if (QMessageBox::question(this, "Reset", 
            "Reset all tracking parameters to defaults?",
            QMessageBox::Yes|QMessageBox::No) == QMessageBox::Yes) {
            updateStatus("System Reset");
        }
    }

    void captureFrame() {
        if (!currentFrame.isNull()) {
            QString fileName = QFileDialog::getSaveFileName(this, "Save Frame", 
                                                        "", "Images (*.png *.jpg)");
            if (!fileName.isEmpty()) {
                currentFrame.save(fileName);
                updateStatus("Frame saved to " + fileName);
            }
        }
    }

    void toggleRecording() {
        isRecording = !isRecording;
        recordBtn->setText(isRecording ? "■ STOP RECORDING" : "● RECORD");
        recordBtn->setStyleSheet(isRecording ? 
            "background-color: #D32F2F; color: white; font-weight: bold;" :
            "background-color: #F44336; color: white;");
        updateStatus(isRecording ? "Recording started" : "Recording stopped");
    }

    // Joystick controls
    void moveUp() { updateStatus("Moving Up"); }
    void moveDown() { updateStatus("Moving Down"); }
    void moveLeft() { updateStatus("Moving Left"); }
    void moveRight() { updateStatus("Moving Right"); }
    void stopMovement() { updateStatus("Movement Stopped"); }
    void emergencyStop() { 
        updateStatus("EMERGENCY STOP ACTIVATED", true); 
        QMessageBox::critical(this, "Emergency Stop", "All movement halted!");
    }

    void showSettings() {
        QDialog dialog(this);
        dialog.setWindowTitle("Settings");
        // Add actual settings widgets here
        dialog.exec();
    }

private:
    // UI Members
    QLabel *videoLabel;
    QLabel *statusLabel;
    QImage currentFrame;

    // Buttons
    QPushButton *modeTrackBtn, *modeAutomaticBtn, *modeManualBtn;
    QPushButton *engagementBtn, *balloonDataBtn, *resetBtn;
    QPushButton *captureBtn, *recordBtn, *settingsBtn;
    QPushButton *upBtn, *downBtn, *leftBtn, *rightBtn;
    QPushButton *emergencyStopBtn;

    // Shared memory members
    int fdBalloon;
    void* ptrBalloon;
    int fdImage;
    void* ptrImage;
    size_t imageSize;
    sem_t *semImage;
    
    // Balloon data cache
    json currentBalloonData;
    bool balloonDataUpdated = false;

    // State
    bool isRecording = false;

    // ======================
    // Helper Methods
    // ======================
    QPushButton* createStyledButton(const QString &text, const QString &color, 
                                int width = 100, int height = 30, bool bold = false) {
        QPushButton *btn = new QPushButton(text, this);
        btn->setMinimumSize(width, height);
        btn->setStyleSheet(QString(
            "QPushButton {"
            "  background-color: %1;"
            "  color: white;"
            "  border: none;"
            "  border-radius: 5px;"
            "  padding: 8px;"
            "  font-weight: %4;"
            "  font-size: 12px;"
            "}"
            "QPushButton:hover {"
            "  background-color: %2;"
            "}"
            "QPushButton:pressed {"
            "  background-color: %3;"
            "}"
            "QPushButton:disabled {"
            "  background-color: #cccccc;"
            "}"
        ).arg(color)
        .arg(adjustColor(color, 20))
        .arg(adjustColor(color, -20))
        .arg(bold ? "bold" : "normal"));
        
        return btn;
    }

    QPushButton* createIconButton(const QString &icon, const QString &color, 
                                int size = 40) {
        QPushButton *btn = new QPushButton(icon, this);
        btn->setFixedSize(size, size);
        btn->setStyleSheet(QString(
            "QPushButton {"
            "  background-color: %1;"
            "  color: white;"
            "  border: none;"
            "  border-radius: %2px;"
            "  font-size: %3px;"
            "}"
            "QPushButton:hover {"
            "  background-color: %4;"
            "}"
            "QPushButton:pressed {"
            "  background-color: %5;"
            "}"
        ).arg(color)
        .arg(size/2)
        .arg(size/2)
        .arg(adjustColor(color, 20))
        .arg(adjustColor(color, -20)));
        
        return btn;
    }

    QString adjustColor(const QString &color, int delta) {
        QColor c(color);
        return c.lighter(100 + delta).name();
    }

    void updateStatus(const QString &message, bool error = false) {
        statusLabel->setText(message);
        if (error) {
            statusLabel->setStyleSheet(
                "QLabel {"
                "  background-color: #D32F2F;"
                "  color: white;"
                "  padding: 8px;"
                "  border-radius: 4px;"
                "  font-weight: bold;"
                "}"
            );
            QTimer::singleShot(3000, this, [this]() {
                statusLabel->setStyleSheet(
                    "QLabel {"
                    "  background-color: #333;"
                    "  color: white;"
                    "  padding: 8px;"
                    "  border-radius: 4px;"
                    "  font-weight: bold;"
                    "}"
                );
            });
        }
    }

    void connectButtons() {
        // Mode buttons
        connect(modeTrackBtn, &QPushButton::clicked, this, &BalloonTracker::setTrackingMode);
        connect(modeAutomaticBtn, &QPushButton::clicked, this, &BalloonTracker::setAutomaticMode);
        connect(modeManualBtn, &QPushButton::clicked, this, &BalloonTracker::setManualMode);
        
        // Action buttons
        connect(engagementBtn, &QPushButton::clicked, this, &BalloonTracker::getEngagementInput);
        connect(balloonDataBtn, &QPushButton::clicked, this, &BalloonTracker::showBalloonData);
        connect(resetBtn, &QPushButton::clicked, this, &BalloonTracker::resetApplication);
        connect(captureBtn, &QPushButton::clicked, this, &BalloonTracker::captureFrame);
        connect(recordBtn, &QPushButton::clicked, this, &BalloonTracker::toggleRecording);
        connect(settingsBtn, &QPushButton::clicked, this, &BalloonTracker::showSettings);
        
        // Joystick controls
        connect(upBtn, &QPushButton::pressed, this, &BalloonTracker::moveUp);
        connect(downBtn, &QPushButton::pressed, this, &BalloonTracker::moveDown);
        connect(leftBtn, &QPushButton::pressed, this, &BalloonTracker::moveLeft);
        connect(rightBtn, &QPushButton::pressed, this, &BalloonTracker::moveRight);
        connect(upBtn, &QPushButton::released, this, &BalloonTracker::stopMovement);
        connect(downBtn, &QPushButton::released, this, &BalloonTracker::stopMovement);
        connect(leftBtn, &QPushButton::released, this, &BalloonTracker::stopMovement);
        connect(rightBtn, &QPushButton::released, this, &BalloonTracker::stopMovement);
        connect(emergencyStopBtn, &QPushButton::clicked, this, &BalloonTracker::emergencyStop);
    }

    void setupTimers() {
        // Memory reading timer (60fps)
        QTimer *readTimer = new QTimer(this);
        connect(readTimer, &QTimer::timeout, this, &BalloonTracker::readSharedMemory);
        readTimer->start(16);  // ~60Hz
        
        // Display update timer (30fps)
        QTimer *displayTimer = new QTimer(this);
        connect(displayTimer, &QTimer::timeout, this, &BalloonTracker::updateDisplay);
        displayTimer->start(33);  // ~30Hz
    }

    // ======================
    // Shared Memory Methods
    // ======================
    void initializeBalloonMemory() {
        fdBalloon = shm_open("BalloonTrackingData", O_RDONLY, 0666);
        if (fdBalloon < 0) {
            updateStatus("Balloon shm_open failed", true);
            return;
        }
        
        ptrBalloon = mmap(nullptr, 4096, PROT_READ, MAP_SHARED, fdBalloon, 0);
        if (ptrBalloon == MAP_FAILED) {
            updateStatus("Balloon mmap failed", true);
            posixClose(fdBalloon);
            fdBalloon = -1;
            return;
        }
    }

    void initializeImageMemory() {
        semImage = sem_open("ProcessedImageData_sem", O_RDWR);
        if (semImage == SEM_FAILED) {
            updateStatus("sem_open failed", true);
            return;
        }

        fdImage = shm_open("ProcessedImageData", O_RDONLY, 0666);
        if (fdImage < 0) {
            updateStatus("shm_open failed", true);
            sem_close(semImage);
            return;
        }
        
        struct stat sb;
        if (fstat(fdImage, &sb) == -1) {
            updateStatus("fstat failed", true);
            posixClose(fdImage);
            fdImage = -1;
            return;
        }
        imageSize = sb.st_size;
        
        ptrImage = mmap(nullptr, imageSize, PROT_READ, MAP_SHARED, fdImage, 0);
        if (ptrImage == MAP_FAILED) {
            updateStatus("Image mmap failed", true);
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

        if (sem_wait(semImage) == -1) {
            updateStatus("sem_wait failed", true);
            return;
        }

        uint32_t frameSize = 0;
        memcpy(&frameSize, ptrImage, sizeof(frameSize));

        if (frameSize > 0 && frameSize < imageSize - sizeof(frameSize)) {
            const uchar* imageData = reinterpret_cast<const uchar*>(ptrImage) + sizeof(frameSize);
            
            if (currentFrame.loadFromData(imageData, frameSize, "JPEG")) {
                QPixmap pixmap = QPixmap::fromImage(currentFrame);
                videoLabel->setPixmap(pixmap.scaled(
                    videoLabel->size(), 
                    Qt::KeepAspectRatio, 
                    // If we want the video to fill the entire box
                    // Qt::IgnoreAspectRatio, 
                    Qt::SmoothTransformation
                ));
            }
        }

        sem_post(semImage);
    }

    // New methods for handling balloon data
    void readBalloonData() {
        if (!ptrBalloon || ptrBalloon == MAP_FAILED) return;

        // Read the length prefix (first 4 bytes)
        uint32_t dataLength = 0;
        memcpy(&dataLength, ptrBalloon, sizeof(dataLength));
        
        if (dataLength == 0 || dataLength > 4096 - sizeof(dataLength)) {
            return;
        }

        // Get pointer to JSON data
        const char* jsonData = reinterpret_cast<const char*>(ptrBalloon) + sizeof(dataLength);
        std::string jsonString(jsonData, dataLength);

        try {
            // Parse JSON
            json newData = json::parse(jsonString);
            
            // Check if the data has actually changed
            if (newData != currentBalloonData) {
                currentBalloonData = newData;
                balloonDataUpdated = true;
                
                // Optional: Update balloon indicator on the UI
                updateBalloonIndicator();
            }
        } catch (const json::parse_error& e) {
            // Handle parsing error silently - no need to alarm the user
            // for every parsing error during periodic checks
        }
    }

    void updateBalloonIndicator() {
        // If there are balloons detected, we can update the UI to show this
        if (currentBalloonData.contains("balloons") && 
            currentBalloonData["balloons"].is_array() &&
            !currentBalloonData["balloons"].empty()) {
            
            int balloonCount = currentBalloonData["balloons"].size();
            balloonDataBtn->setText(QString("BALLOON DATA (%1)").arg(balloonCount));
            
            // Optionally highlight the button when new data arrives
            balloonDataBtn->setStyleSheet(
                "QPushButton {"
                "  background-color: #607D8B;"
                "  color: white;"
                "  border: 2px solid #FFC107;"  // Yellow border for highlighting
                "  border-radius: 5px;"
                "  padding: 8px;"
                "  font-size: 12px;"
                "}"
                "QPushButton:hover {"
                "  background-color: #78909C;"
                "}"
                "QPushButton:pressed {"
                "  background-color: #455A64;"
                "}"
            );
            
            // Reset the button style after a brief period
            QTimer::singleShot(2000, this, [this]() {
                balloonDataBtn->setStyleSheet(
                    "QPushButton {"
                    "  background-color: #607D8B;"
                    "  color: white;"
                    "  border: none;"
                    "  border-radius: 5px;"
                    "  padding: 8px;"
                    "  font-size: 12px;"
                    "}"
                    "QPushButton:hover {"
                    "  background-color: #78909C;"
                    "}"
                    "QPushButton:pressed {"
                    "  background-color: #455A64;"
                    "}"
                );
            });
        } else {
            // Reset to default if no balloons
            balloonDataBtn->setText("BALLOON DATA");
        }
    }

    void displayBalloonData() {
        QDialog dialog(this);
        dialog.setWindowTitle("Balloon Data");
        dialog.resize(600, 500);

        QTextEdit *textEdit = new QTextEdit(&dialog);
        textEdit->setReadOnly(true);
        textEdit->setFont(QFont("Courier New", 10));  // Monospaced font for alignment
        textEdit->setLineWrapMode(QTextEdit::NoWrap);

        QVBoxLayout *layout = new QVBoxLayout(&dialog);
        layout->addWidget(textEdit);

        if (!ptrBalloon || ptrBalloon == MAP_FAILED) {
            textEdit->setText("Error: Shared memory not initialized");
            dialog.exec();
            return;
        }

        // Read the latest balloon data
        readBalloonData();

        // Format the output
        QString output;
        QTextStream stream(&output);

        if (currentBalloonData.contains("balloons") && currentBalloonData["balloons"].is_array()) {
            stream << "Detected Balloons: " << currentBalloonData["balloons"].size() << "\n";
            stream << "--------------------------------------------------\n";

            for (const auto& balloon : currentBalloonData["balloons"]) {
                try {
                    int id = balloon.value("id", -1);
                    std::string color = balloon.value("color", "unknown");
                    int x1 = balloon.value("x1", 0);
                    int y1 = balloon.value("y1", 0);
                    int x2 = balloon.value("x2", 0);
                    int y2 = balloon.value("y2", 0);
                    int width = x2 - x1;
                    int height = y2 - y1;

                    stream << QString("ID:       %1\n").arg(id, 4);
                    stream << QString("Color:    %1\n").arg(QString::fromStdString(color));
                    stream << QString("Position: (%1,%2) to (%3,%4)\n")
                            .arg(x1, 4).arg(y1, 4)
                            .arg(x2, 4).arg(y2, 4);
                    stream << QString("Size:     %1 x %2 pixels\n").arg(width, 4).arg(height, 4);
                    stream << "--------------------------------------------------\n";
                } catch (const json::exception& e) {
                    stream << "Error parsing balloon entry: " << e.what() << "\n";
                }
            }
        } else {
            stream << "No balloon data found\n";
        }

        textEdit->setText(output);
        dialog.exec();
    }
};

int QRun(int argc, char *argv[]) {
    QApplication app(argc, argv);

    // Set application style
    app.setStyle("Fusion");
    
    // Set dark palette for the application
    QPalette darkPalette;
    darkPalette.setColor(QPalette::Window, QColor(53, 53, 53));
    darkPalette.setColor(QPalette::WindowText, Qt::white);
    darkPalette.setColor(QPalette::Base, QColor(25, 25, 25));
    darkPalette.setColor(QPalette::AlternateBase, QColor(53, 53, 53));
    darkPalette.setColor(QPalette::ToolTipBase, Qt::white);
    darkPalette.setColor(QPalette::ToolTipText, Qt::white);
    darkPalette.setColor(QPalette::Text, Qt::white);
    darkPalette.setColor(QPalette::Button, QColor(53, 53, 53));
    darkPalette.setColor(QPalette::ButtonText, Qt::white);
    darkPalette.setColor(QPalette::BrightText, Qt::red);
    darkPalette.setColor(QPalette::Link, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::Highlight, QColor(42, 130, 218));
    darkPalette.setColor(QPalette::HighlightedText, Qt::black);
    app.setPalette(darkPalette);

    // Create and show main window
    BalloonTracker window;
    window.show();

    return app.exec();
}

#include "main.moc"