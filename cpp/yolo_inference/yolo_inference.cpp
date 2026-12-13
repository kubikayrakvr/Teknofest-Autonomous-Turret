#include <torch/script.h>
#include <opencv2/opencv.hpp>
#include <iostream>
#include <chrono>
#include <numeric>
#include <ATen/ATen.h>
#include <torch/nn/functional.h>

// Constants
const int IMG_SIZE = 640;
const float CONF_THRESH = 0.5;
const std::vector<cv::Scalar> COLORS = {
    cv::Scalar(0, 255, 0),   // Green (balloons)
    cv::Scalar(0, 0, 255),   // Red
    cv::Scalar(255, 0, 0)    // Blue
};

// Preprocess image on GPU
torch::Tensor preprocess(cv::Mat& frame, torch::Device device) {
    // Convert to tensor and move to GPU
    torch::Tensor tensor = torch::from_blob(
        frame.data, {1, frame.rows, frame.cols, 3}, torch::kByte).to(device);
    
    // GPU-accelerated preprocessing
    tensor = tensor.permute({0, 3, 1, 2})          // BHWC -> BCHW
                  .to(torch::kFloat32)             // Convert to float
                  .div(255)                        // Normalize
                  .contiguous();
    
    // Resize on GPU
    tensor = torch::nn::functional::interpolate(
        tensor, 
        torch::nn::functional::InterpolateFuncOptions()
            .size(std::vector<int64_t>{IMG_SIZE, IMG_SIZE})
            .mode(torch::kBilinear)
            .align_corners(false));
    
    return tensor;
}

void process_output(torch::Tensor output, cv::Mat& frame, std::vector<double>& proc_times) {
    auto start = std::chrono::high_resolution_clock::now();
    
    try {
        // 1. Safely handle output tensor
        if (!output.defined()) {
            std::cerr << "Undefined output tensor" << std::endl;
            return;
        }

        // 2. Verify tensor dimensions
        if (output.dim() != 3 || output.size(0) != 1) {
            std::cerr << "Unexpected output dimensions: " << output.sizes() << std::endl;
            return;
        }

        // 3. Remove batch dimension safely
        output = output.squeeze(0);
        if (output.dim() != 2 || output.size(0) != 5) {
            std::cerr << "Unexpected squeezed dimensions: " << output.sizes() << std::endl;
            return;
        }

        // 4. Access tensor data safely
        auto boxes = output.slice(0, 0, 4);
        auto confidences = output[4];
        
        // 5. Check for empty tensors
        if (boxes.numel() == 0 || confidences.numel() == 0) {
            std::cerr << "Empty detection results" << std::endl;
            return;
        }
    auto start = std::chrono::high_resolution_clock::now();
    
    try {
        // Remove batch dimension if present
        if (output.dim() == 3) {
            output = output.squeeze(0); // [5, 8400]
        }
        
        // Check output format - expecting [5, 8400] where 5 = [x,y,w,h,conf]
        if (output.size(0) != 5) {
            throw std::runtime_error("Unexpected output format");
        }
        
        // Extract boxes and confidence
        auto boxes = output.slice(0, 0, 4); // [4, 8400]
        auto confidences = output[4];       // [8400]
        
        // Filter by confidence
        auto keep = confidences > CONF_THRESH;
        int num_dets = keep.sum().item<int>();
        
        if (num_dets == 0) {
            return; // No detections
        }
        
        // Get filtered boxes
        auto boxes_filtered = boxes.index({torch::indexing::Slice(), keep}); // [4, num_dets]
        auto confs_filtered = confidences.index({keep}); // [num_dets]
        
        // Convert boxes from cxcywh to xyxy
        auto cx = boxes_filtered[0] * frame.cols;
        auto cy = boxes_filtered[1] * frame.rows;
        auto w = boxes_filtered[2] * frame.cols;
        auto h = boxes_filtered[3] * frame.rows;
        
        auto x1 = (cx - w/2).clamp(0, frame.cols - 1);
        auto y1 = (cy - h/2).clamp(0, frame.rows - 1);
        auto x2 = (cx + w/2).clamp(0, frame.cols - 1);
        auto y2 = (cy + h/2).clamp(0, frame.rows - 1);
        
        // Draw all detections (single class)
        for (int i = 0; i < num_dets; i++) {
            float conf = confs_filtered[i].item<float>();
            
            cv::rectangle(frame, 
                cv::Point(x1[i].item<float>(), y1[i].item<float>()),
                cv::Point(x2[i].item<float>(), y2[i].item<float>()),
                COLORS[0], 2);
                
            std::string label = cv::format("Object %.2f", conf);
            cv::putText(frame, label, 
                cv::Point(x1[i].item<float>(), y1[i].item<float>() - 10), 
                cv::FONT_HERSHEY_SIMPLEX, 0.6, COLORS[0], 2);
        }
    } catch (const std::exception& e) {
        std::cerr << "Error in process_output: " << e.what() << std::endl;
    }
    
    proc_times.push_back(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::high_resolution_clock::now() - start).count());
    } catch (const std::exception& e) {
        std::cerr << "Exception in process_output: " << e.what() << std::endl;
    }
    
    proc_times.push_back(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::high_resolution_clock::now() - start).count());
}

int main(int argc, char** argv) {
    const char* model_path = argc > 1 ? argv[1] : "models/11vn_best.torchscript";
    // Device setup
    torch::Device device(torch::kCUDA);
    torch::NoGradGuard no_grad;
    
    // Model loading
    torch::jit::script::Module model;
    try {
        model = torch::jit::load(model_path);
        model.to(device);
        model.eval();
    } catch (const c10::Error& e) {
        std::cerr << "Error loading model: " << e.what() << std::endl;
        return -1;
    }

    // Robust webcam initialization
    cv::VideoCapture cap;
    int api_preference = cv::CAP_V4L2;
    if (!cap.open(0, api_preference)) {
        api_preference = cv::CAP_ANY;
        if (!cap.open(0, api_preference)) {
            std::cerr << "ERROR: Could not open webcam with any backend!" << std::endl;
            return -1;
        }
    }
    
    // Warm-up camera
    for (int i = 0; i < 5; i++) {
        cv::Mat warmup_frame;
        cap >> warmup_frame;
        if (warmup_frame.empty()) {
            std::cerr << "Warmup frame failed!" << std::endl;
            break;
        }
    }
    
    cap.set(cv::CAP_PROP_FRAME_WIDTH, 1280);
    cap.set(cv::CAP_PROP_FRAME_HEIGHT, 720);

    // Performance tracking
    std::vector<double> frame_times;
    std::vector<double> proc_times;
    cv::namedWindow("YOLOv8 Detection", cv::WINDOW_NORMAL);
    
    while (true) {
        auto frame_start = std::chrono::high_resolution_clock::now();
        cv::Mat frame;
        cap >> frame;
        if (frame.empty()) {
            std::cerr << "Empty frame received!" << std::endl;
            break;
        }

        // Inference pipeline
        auto preprocess_start = std::chrono::high_resolution_clock::now();
        torch::Tensor input = preprocess(frame, device);
        
        auto inference_start = std::chrono::high_resolution_clock::now();
        torch::Tensor output = model.forward({input}).toTensor().cpu();
        
        // Process and display
        process_output(output, frame, proc_times);
        
        // Calculate FPS
        auto frame_end = std::chrono::high_resolution_clock::now();
        double frame_time = std::chrono::duration_cast<std::chrono::milliseconds>(
            frame_end - frame_start).count();
        frame_times.push_back(frame_time);
        
        // Display stats
        double avg_fps = 1000.0 / (std::accumulate(
            frame_times.end()-10, frame_times.end(), 0.0) / 
            std::min(10, (int)frame_times.size()));
        
        cv::putText(frame, cv::format("FPS: %.1f", avg_fps), 
                   cv::Point(10, 30), cv::FONT_HERSHEY_SIMPLEX, 1, 
                   cv::Scalar(0, 0, 255), 2);
        
        // Terminal output
        std::cout << "\rFrame: " << frame_times.size() 
                  << " | FPS: " << avg_fps
                  << " | Proc: " << proc_times.back() << "ms"
                  << " | Inference: " << std::chrono::duration_cast<
                     std::chrono::milliseconds>(frame_end - inference_start).count() << "ms"
                  << std::flush;

        cv::imshow("YOLOv8 Detection", frame);
        if (cv::waitKey(1) == 27) break;
    }

    // Final performance report
    double avg_frame = std::accumulate(frame_times.begin(), frame_times.end(), 0.0) / frame_times.size();
    double avg_proc = std::accumulate(proc_times.begin(), proc_times.end(), 0.0) / proc_times.size();
    
    std::cout << "\n\n--- Performance Summary ---\n"
              << "Avg FPS: " << 1000.0 / avg_frame << "\n"
              << "Avg Frame Time: " << avg_frame << "ms\n"
              << "Avg Processing Time: " << avg_proc << "ms\n"
              << "Total Frames Processed: " << frame_times.size() << std::endl;
              
    cap.release();
    cv::destroyAllWindows();
    return 0;
}
