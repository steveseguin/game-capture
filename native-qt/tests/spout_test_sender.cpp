#include <SpoutLibrary.h>
#include "versus/video/frame_waiter.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kDefaultWidth = 640;
constexpr int kDefaultHeight = 360;
constexpr int kDefaultFps = 30;
constexpr int kDefaultDurationMs = 30000;

int parseIntArg(const std::string &value, int fallback) {
    try {
        size_t parsed = 0;
        const int result = std::stoi(value, &parsed);
        return parsed == value.size() ? result : fallback;
    } catch (...) {
        return fallback;
    }
}

void drawFrame(std::vector<uint8_t> &pixels, int width, int height, int frameIndex) {
    std::fill(pixels.begin(), pixels.end(), 0);

    const int boxSize = std::max(32, std::min(width, height) / 4);
    const int travel = std::max(1, width - boxSize);
    const int boxX = (frameIndex * 9) % travel;
    const int boxY = std::max(0, (height - boxSize) / 2);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            const bool inBox = x >= boxX && x < boxX + boxSize && y >= boxY && y < boxY + boxSize;
            const int dx = x - (width / 2);
            const int dy = y - (height / 2);
            const int radiusSq = dx * dx + dy * dy;
            const int inner = std::max(1, std::min(width, height) / 6);
            const int outer = std::max(inner + 1, std::min(width, height) / 4);
            const bool inRing = radiusSq >= inner * inner && radiusSq <= outer * outer;

            if (inBox) {
                pixels[idx + 0] = 255;  // B
                pixels[idx + 1] = 90;   // G
                pixels[idx + 2] = 40;   // R
                pixels[idx + 3] = 255;  // A
            } else if (inRing) {
                pixels[idx + 0] = 80;
                pixels[idx + 1] = 220;
                pixels[idx + 2] = 255;
                pixels[idx + 3] = 128;
            }
        }
    }
}

void setFixtureColor(uint8_t *pixel, bool postEpoch) {
    pixel[0] = 255;                    // B
    pixel[1] = postEpoch ? 255 : 96;   // G
    pixel[2] = 32;                     // R
}

bool readPostEpoch(const std::string &epochFile) {
    if (epochFile.empty()) {
        return false;
    }
    std::ifstream input(epochFile);
    std::string value;
    if (!input || !std::getline(input, value)) {
        return false;
    }
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value.rfind("post", 0) == 0;
}

// The local Chrome receiver reads the low 16 bits of wall time in milliseconds.
// Mirror vertically for both GL orientations. Complementary rows let the
// receiver reject undecodable stamps after scaling or lossy compression.
void drawTimestamp(std::vector<uint8_t> &pixels, int width, int height) {
    using namespace std::chrono;
    const auto stamp = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    for (int bit = 0; bit < 16; ++bit) {
        const int left = width * (8 + bit) / 32;
        const int right = width * (9 + bit) / 32;
        for (int row = 0; row < 2; ++row) {
            const uint8_t level = ((stamp >> bit) & 1) == row ? 255 : 0;
            const int center = height * (2 + row) / 8;
            for (int y = center - height / 32; y < center + height / 32; ++y) {
                for (int line : {y, height - 1 - y}) {
                    auto *pixel = pixels.data() + (size_t(line) * width + left) * 4;
                    for (int x = left; x < right; ++x, pixel += 4) {
                        pixel[0] = pixel[1] = pixel[2] = level;
                        pixel[3] = 255;
                    }
                }
            }
        }
    }
}

void drawAlphaChecker(std::vector<uint8_t> &pixels, int width, int height, bool postEpoch) {
    std::fill(pixels.begin(), pixels.end(), 0);

    const int cellSize = std::max(16, std::min(width, height) / 8);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx =
                (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            const bool opaque = ((x / cellSize) + (y / cellSize)) % 2 == 0;
            if (!opaque) {
                continue;
            }
            setFixtureColor(&pixels[idx], postEpoch);
            pixels[idx + 3] = 255;  // A
        }
    }
}

void drawAlphaMovingEdge(std::vector<uint8_t> &pixels, int width, int height, int frameIndex, bool postEpoch) {
    std::fill(pixels.begin(), pixels.end(), 0);

    const int boxWidth = std::max(48, width / 4);
    const int boxHeight = std::max(48, height / 3);
    const int travel = std::max(1, width - boxWidth);
    const int boxX = (frameIndex * 9) % travel;
    const int boxY = std::max(0, (height - boxHeight) / 2);

    for (int y = boxY; y < std::min(height, boxY + boxHeight); ++y) {
        for (int x = boxX; x < std::min(width, boxX + boxWidth); ++x) {
            const size_t idx =
                (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            setFixtureColor(&pixels[idx], postEpoch);
            pixels[idx + 3] = 255;  // A
        }
    }
}

void drawAlphaOpaque(std::vector<uint8_t> &pixels, int width, int height, bool postEpoch) {
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx =
                (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            setFixtureColor(&pixels[idx], postEpoch);
            pixels[idx + 3] = 255;  // A
        }
    }
}

void drawAlphaHalf(std::vector<uint8_t> &pixels, int width, int height, bool postEpoch) {
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx =
                (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
            setFixtureColor(&pixels[idx], postEpoch);
            pixels[idx + 3] = 128;  // A
        }
    }
}

std::string lowerCopy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

}  // namespace

int main(int argc, char **argv) {
    std::string name = "Game Capture Spout Alpha Test";
    int width = kDefaultWidth;
    int height = kDefaultHeight;
    int fps = kDefaultFps;
    int durationMs = kDefaultDurationMs;
    int resizeAfterMs = 0;
    int resizeWidth = 0;
    int resizeHeight = 0;
    int senderFormat = 0;
    std::string pattern = "animated";
    std::string epochFile;
    std::string frameTracePath;
    bool precisePacing = true;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--name=", 0) == 0) {
            name = arg.substr(7);
        } else if (arg.rfind("--width=", 0) == 0) {
            width = parseIntArg(arg.substr(8), width);
        } else if (arg.rfind("--height=", 0) == 0) {
            height = parseIntArg(arg.substr(9), height);
        } else if (arg.rfind("--fps=", 0) == 0) {
            fps = parseIntArg(arg.substr(6), fps);
        } else if (arg.rfind("--duration-ms=", 0) == 0) {
            durationMs = parseIntArg(arg.substr(14), durationMs);
        } else if (arg.rfind("--resize-after-ms=", 0) == 0) {
            resizeAfterMs = parseIntArg(arg.substr(18), resizeAfterMs);
        } else if (arg.rfind("--resize-width=", 0) == 0) {
            resizeWidth = parseIntArg(arg.substr(15), resizeWidth);
        } else if (arg.rfind("--resize-height=", 0) == 0) {
            resizeHeight = parseIntArg(arg.substr(16), resizeHeight);
        } else if (arg.rfind("--format=", 0) == 0) {
            senderFormat = std::max(0, parseIntArg(arg.substr(9), senderFormat));
        } else if (arg.rfind("--pattern=", 0) == 0) {
            pattern = lowerCopy(arg.substr(10));
        } else if (arg.rfind("--epoch-file=", 0) == 0) {
            epochFile = arg.substr(13);
        } else if (arg.rfind("--frame-trace=", 0) == 0) {
            frameTracePath = arg.substr(14);
        } else if (arg == "--precise-pacing=0") {
            precisePacing = false;
        }
    }

    versus::video::detail::FrameWaiter frameWaiter;
    std::ofstream frameTrace;
    if (!frameTracePath.empty()) {
        frameTrace.open(frameTracePath, std::ios::app);
        frameTrace << "now100ns,wallMs,frame,ok\n";
    }
    width = std::clamp(width, 64, 3840);
    height = std::clamp(height, 64, 2160);
    fps = std::clamp(fps, 1, 120);
    durationMs = std::max(1000, durationMs);
    resizeAfterMs = std::clamp(resizeAfterMs, 0, durationMs);
    resizeWidth = resizeWidth > 0 ? std::clamp(resizeWidth, 64, 3840) : width;
    resizeHeight = resizeHeight > 0 ? std::clamp(resizeHeight, 64, 2160) : height;
    if (pattern != "animated" && pattern != "detail" && pattern != "timestamp" && pattern != "color-bars" && pattern != "static" && pattern != "alpha-checker" &&
        pattern != "alpha-moving-edge" && pattern != "alpha-opaque" && pattern != "alpha-half" && pattern != "alpha-half-premultiplied") {
        std::cerr << "Unknown --pattern value '" << pattern
                  << "'; expected animated, detail, timestamp, color-bars, static, alpha-checker, alpha-moving-edge, alpha-opaque, alpha-half, or alpha-half-premultiplied\n";
        return 4;
    }

    SPOUTLIBRARY *sender = GetSpout();
    if (!sender) {
        std::cerr << "GetSpout failed\n";
        return 2;
    }

    if (!sender->CreateOpenGL(nullptr)) {
        std::cerr << "CreateOpenGL failed\n";
        sender->Release();
        return 3;
    }

    if (senderFormat > 0) {
        sender->SetSenderFormat(static_cast<DWORD>(senderFormat));
    }
    sender->SetSenderName(name.c_str());
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    bool redrawStaticPattern = true;

    std::cout << "SPOUT_TEST_SENDER_READY name=" << name
              << " width=" << width
              << " height=" << height
              << " fps=" << fps
              << " pattern=" << pattern
              << " epoch_file=" << (epochFile.empty() ? "none" : epochFile)
              << std::endl;

    const auto start = std::chrono::steady_clock::now();
    const auto frameInterval = std::chrono::duration<double>(1.0 / static_cast<double>(std::max(1, fps)));
    auto nextFrameTime = std::chrono::steady_clock::now();
    int frame = 0;
    bool resized = false;
    bool postEpoch = readPostEpoch(epochFile);
    while (std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - start)
               .count() < durationMs) {
        const int elapsedMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start)
            .count());
        if (!resized && resizeAfterMs > 0 && elapsedMs >= resizeAfterMs) {
            width = resizeWidth;
            height = resizeHeight;
            pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
            resized = true;
            redrawStaticPattern = true;
            std::cout << "SPOUT_TEST_SENDER_RESIZED name=" << name
                      << " width=" << width
                      << " height=" << height
                      << std::endl;
        }
        const bool nextPostEpoch = readPostEpoch(epochFile);
        if (nextPostEpoch != postEpoch) {
            postEpoch = nextPostEpoch;
            redrawStaticPattern = true;
            std::cout << "SPOUT_TEST_SENDER_EPOCH name=" << name
                      << " epoch=" << (postEpoch ? "post" : "pre")
                      << " frame=" << frame
                      << std::endl;
        }
        if (pattern == "static") {
            if (redrawStaticPattern) {
                drawFrame(pixels, width, height, 0);
                redrawStaticPattern = false;
            }
            ++frame;
        } else if (pattern == "alpha-checker") {
            if (redrawStaticPattern) {
                drawAlphaChecker(pixels, width, height, postEpoch);
                redrawStaticPattern = false;
            }
            ++frame;
        } else if (pattern == "alpha-moving-edge") {
            drawAlphaMovingEdge(pixels, width, height, frame++, postEpoch);
        } else if (pattern == "alpha-opaque") {
            if (redrawStaticPattern) {
                drawAlphaOpaque(pixels, width, height, postEpoch);
                redrawStaticPattern = false;
            }
            ++frame;
        } else if (pattern == "alpha-half" || pattern == "alpha-half-premultiplied") {
            if (redrawStaticPattern) {
                drawAlphaHalf(pixels, width, height, postEpoch);
                if (pattern == "alpha-half-premultiplied") {
                    for (size_t i = 0; i < pixels.size(); i += 4) {
                        for (int c = 0; c < 3; ++c) pixels[i + c] = (pixels[i + c] * 128 + 127) / 255;
                    }
                }
                redrawStaticPattern = false;
            }
            ++frame;
        } else {
            drawFrame(pixels, width, height, frame++);
            if (pattern == "timestamp") drawTimestamp(pixels, width, height);
            if (pattern == "detail") {
                // Force realistic high packet rates even at 12 Mbps. Update
                // a seeded texture inside the animated scene on every frame.
                uint32_t state = static_cast<uint32_t>(frame);
                for (int y = 0; y < height / 4; ++y) {
                    for (int x = 0; x < width; ++x) {
                        state = 1664525u * state + 1013904223u;
                        const auto i = (size_t(y) * width + x) * 4;
                        pixels[i] = pixels[i+1] = pixels[i+2] = uint8_t(state >> 24);
                    }
                }
            }
            if (pattern == "color-bars") {
                const uint8_t colors[8][3] = {{180,60,60},{60,180,60},{60,60,180},{180,180,60},
                                             {60,180,180},{180,60,180},{128,128,128},{240,240,240}};
                // Retain the original top row for cross-encoder comparisons.
                // Below it, add 75% bars and a black-to-white neutral scale.
                const uint8_t bars[8][3] = {{191,191,191},{191,191,0},{0,191,191},{0,191,0},
                                           {191,0,191},{191,0,0},{0,0,191},{0,0,0}};
                for (int y = 0; y < 3 * height / 8; ++y) {
                    for (int x = 0; x < width; ++x) {
                        const int slot = std::min(7, x * 8 / width);
                        const uint8_t gray = uint8_t((slot * 255 + 3) / 7);
                        const uint8_t neutral[3] = {gray, gray, gray};
                        const auto *rgb = y < height / 8 ? colors[slot] : y < height / 4 ? bars[slot] : neutral;
                        const size_t i = (static_cast<size_t>(y) * width + x) * 4;
                        pixels[i] = rgb[2]; pixels[i + 1] = rgb[1]; pixels[i + 2] = rgb[0]; pixels[i + 3] = 255;
                    }
                }
            }
        }
        const bool sent = sender->SendImage(pixels.data(), static_cast<unsigned int>(width), static_cast<unsigned int>(height), GL_BGRA, false);
        if (frameTrace.is_open() && frame <= 100000) {
            frameTrace << std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count() / 100 << ','
                << std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count() << ',' << frame - 1 << ',' << sent << '\n';
        }
        nextFrameTime += std::chrono::duration_cast<std::chrono::steady_clock::duration>(frameInterval);
        if (precisePacing) frameWaiter.waitUntil(nextFrameTime);
        else std::this_thread::sleep_until(nextFrameTime);
    }

    sender->ReleaseSender();
    sender->CloseOpenGL();
    sender->Release();
    return 0;
}
