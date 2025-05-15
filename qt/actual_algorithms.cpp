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
                QStringList balloonEntries;
                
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
                        
                        // Simplified string formatting
                        balloonEntries << QString(
                            "ID: %1 | Color: %2\n"
                            "Position: (%3,%4) to (%5,%6)\n"
                            "Size: %7x%8 px\n"
                        )
                        .arg(bd.id)
                        .arg(QString::fromStdString(bd.color))
                        .arg(bd.x1).arg(bd.y1)
                        .arg(bd.x2).arg(bd.y2)
                        .arg(bd.x2 - bd.x1)
                        .arg(bd.y2 - bd.y1);
                    }
                }
                
                {
                    std::lock_guard<std::mutex> lock(balloonMutex);
                    balloons = std::move(tmp);
                    balloonInfoText->setText(balloonEntries.join("\n"));
                }
            } catch(...) {
                statusLabel->setText("JSON parse error");
            }
        }
    }