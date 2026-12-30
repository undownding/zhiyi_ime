// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "reader.h"
#include "text.h"

#include <openvino/openvino.hpp>
#include <openvino/runtime/intel_npu/properties.hpp>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace cxxime::chat {
namespace {

// Static shapes work on the first generation of Core Ultra NPUs too, and avoid recompilation
// when the chat window changes size. PP-OCRv4 reads BGR, in three separate planes.
constexpr int kDetWidth = 960, kDetHeight = 640;
constexpr int kRecWidth = 480, kRecHeight = 48;
constexpr int kClasses = 6625; // blank + ppocr_keys_v1 + space

struct Network {
    ov::InferRequest request;
    ov::Tensor input, output;

    Network(ov::Core& core, const std::filesystem::path& path, int width, int height,
            const ov::Shape& expected) {
        auto model = core.read_model(path);
        model->reshape(ov::PartialShape{1, 3, height, width});
        // Use the compiler in the Intel driver. No CPU/GPU fallback and no bundled compiler.
        auto compiled = core.compile_model(
            model, "NPU", ov::intel_npu::compiler_type(ov::intel_npu::CompilerType::DRIVER));
        const auto devices = compiled.get_property(ov::execution_devices);
        if (devices.size() != 1 || devices.front().rfind("NPU", 0) != 0)
            throw std::runtime_error("NPU required");
        request = compiled.create_infer_request();
        input = request.get_input_tensor();
        output = request.get_output_tensor();
        if (input.get_element_type() != ov::element::f32 ||
            output.get_element_type() != ov::element::f32 || output.get_shape() != expected ||
            !input.is_continuous() || !output.is_continuous())
            throw std::runtime_error("Unexpected OCR model");
        std::memset(input.data(), 0, input.get_byte_size());
        request.infer(); // warm up the device with a blank image, never a chat
    }

    // Clear the reusable host tensors even if inference fails or the job is cancelled.
    struct Clear {
        Network& net;
        ~Clear() {
            SecureZeroMemory(net.input.data(), net.input.get_byte_size());
            SecureZeroMemory(net.output.data(), net.output.get_byte_size());
        }
    };
};

bool dark_background(Pixels image) {
    int dark = 0, total = 0;
    for (int y = 0; y < image.height; y += 11) {
        for (int x = 0; x < image.width; x += 11) {
            const auto* p = image.bgra + y * image.stride + x * 4;
            dark += p[0] + p[1] + p[2] < 3 * 112;
            ++total;
        }
    }
    return dark * 2 > total;
}

// Bilinear resize and normalisation into the model's own input tensor, with zero padding.
void prepare(Pixels image, Box src, bool invert, int w, int h, Network& net, bool detect) {
    const int width = detect ? kDetWidth : kRecWidth;
    const int plane = width * (detect ? kDetHeight : kRecHeight);
    const float mean[] = {0.485f, 0.456f, 0.406f};
    const float deviation[] = {0.229f, 0.224f, 0.225f};
    float* data = net.input.data<float>();
    std::fill_n(data, plane * 3, 0.f);
    for (int y = 0; y < h; ++y) {
        const float sy = (std::max)(0.f, (y + 0.5f) * src.height() / h - 0.5f);
        const int y0 = src.top + static_cast<int>(sy);
        const float dy = sy - static_cast<int>(sy);
        const auto* upper = image.bgra + y0 * image.stride;
        const auto* lower = y0 + 1 < src.bottom ? upper + image.stride : upper;
        for (int x = 0; x < w; ++x) {
            const float sx = (std::max)(0.f, (x + 0.5f) * src.width() / w - 0.5f);
            const int x0 = src.left + static_cast<int>(sx);
            const int x1 = (std::min)(src.right - 1, x0 + 1);
            const float dx = sx - static_cast<int>(sx);
            for (int c = 0; c < 3; ++c) {
                const float a = upper[4 * x0 + c] * (1 - dx) + upper[4 * x1 + c] * dx;
                const float b = lower[4 * x0 + c] * (1 - dx) + lower[4 * x1 + c] * dx;
                const float value = (a * (1 - dy) + b * dy) / 255.f;
                const float v = invert ? 1.f - value : value;
                data[c * plane + y * width + x] =
                    detect ? (v - mean[c]) / deviation[c] : 2 * v - 1.f;
            }
        }
    }
}

class NpuReader final : public Reader {
public:
    explicit NpuReader(const std::filesystem::path& dir)
        : detector_(core_, dir / L"det.onnx", kDetWidth, kDetHeight, {1, 1, kDetHeight, kDetWidth})
        , recognizer_(core_, dir / L"rec.onnx", kRecWidth, kRecHeight,
                      {1, kRecWidth / 8, kClasses}) {
        std::ifstream in(dir / L"keys.txt");
        for (std::string key; std::getline(in, key);)
            alphabet_.push_back(key);
        alphabet_.emplace_back(" ");
        if (alphabet_.size() != kClasses) throw std::runtime_error("Wrong OCR alphabet");
    }

    void release() noexcept override { delete this; }

    bool recognize(Pixels image, char* text, std::size_t bytes, bool (*cancelled)(void*),
                   void* job) noexcept override {
        if (!text || !bytes) return false;
        *text = '\0';
        if (!image.bgra || image.width < 32 || image.width > 4096 || image.height < 16 ||
            image.height > 4096 || image.stride < image.width * 4 || image.stride > 65536)
            return false;
        try {
            const auto stale = [&] { return cancelled && cancelled(job); };
            Network::Clear clear_det{detector_}, clear_rec{recognizer_};
            const float scale =
                (std::min)({2.f, float(kDetWidth) / image.width, float(kDetHeight) / image.height});
            const int w = static_cast<int>(image.width * scale),
                      h = static_cast<int>(image.height * scale);
            const bool invert = dark_background(image);
            prepare(image, {0, 0, image.width, image.height}, invert, w, h, detector_, true);
            if (stale()) return false;
            detector_.request.infer();
            const auto boxes = text_boxes(detector_.output.data<float>(), kDetWidth, w, h);
            std::vector<Line> lines;
            for (const Box& box : boxes) {
                if (stale()) return false;
                // Expand the core in the original image. The detector image is often smaller.
                const float pad = box.height() * 0.75f;
                Box src{(std::max)(0, int((box.left - pad) / scale)),
                        (std::max)(0, int((box.top - pad) / scale)),
                        (std::min)(image.width, int(std::ceil((box.right + pad) / scale))),
                        (std::min)(image.height, int(std::ceil((box.bottom + pad) / scale)))};
                const int rw = (std::min)(kRecWidth, (src.width() * kRecHeight + src.height() - 1) /
                                                         src.height());
                prepare(image, src, invert, rw, kRecHeight, recognizer_, false);
                recognizer_.request.infer();
                // Sender labels are often the same height as the text but much fainter.
                int lo = 255, hi = 0;
                for (int y = src.top; y < src.bottom; ++y) {
                    for (int x = src.left; x < src.right; ++x) {
                        const int green = image.bgra[y * image.stride + x * 4 + 1];
                        lo = (std::min)(lo, green);
                        hi = (std::max)(hi, green);
                    }
                }
                lines.push_back(
                    {box, decode_line(recognizer_.output.data<float>(), kRecWidth / 8, alphabet_),
                     hi - lo});
            }
            const std::string result = conversation(lines, w);
            if (result.empty() || result.size() >= bytes || stale()) return false;
            std::memcpy(text, result.c_str(), result.size() + 1);
            return true;
        } catch (...) {
            return false;
        }
    }

private:
    ov::Core core_;
    Network detector_, recognizer_;
    std::vector<std::string> alphabet_{""}; // CTC blank at 0
};

} // namespace

extern "C" __declspec(dllexport) Reader* zhiyi_open_chat_ocr(const wchar_t* directory) noexcept {
    try {
        return new NpuReader(directory);
    } catch (...) {
        return nullptr; // missing model, unavailable NPU, incompatible driver
    }
}

} // namespace cxxime::chat
