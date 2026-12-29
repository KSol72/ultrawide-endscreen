#pragma once

// Reads GIF files, because the game itself can't.
// Contains no game code, so it can be checked outside of Geometry Dash.

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace wall {

class Gif {
public:
    // Anything bigger would not fit into a texture anyway.
    static constexpr size_t MAX_PIXELS = 4096 * 4096;

    static bool matches(std::span<uint8_t const> data) {
        return data.size() >= 6 && (!std::memcmp(data.data(), "GIF87a", 6) || !std::memcmp(data.data(), "GIF89a", 6));
    }

    // Returns nothing if there is no picture in the file. Files that are cut off or damaged
    // further back are played as far as possible.
    static std::optional<Gif> open(std::vector<uint8_t> data) {
        Gif gif;
        gif.m_data = std::move(data);
        if (!gif.findFrames()) return std::nullopt;
        return gif;
    }

    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }
    size_t getFrameCount() const { return m_frames.size(); }

    // Draws the next frame and returns how long to show it, in seconds. Starts over after the
    // last one.
    float next() {
        if (m_index == m_frames.size()) m_index = 0;
        if (m_index == 0) {
            std::ranges::fill(m_pixels, uint8_t(0));
            m_saved.clear();
        }
        else {
            this->dispose(m_frames[m_index - 1]);
        }
        auto const& frame = m_frames[m_index++];
        if (frame.disposal == 3) m_saved = m_pixels;
        this->draw(frame);
        return frame.delay;
    }

    // RGBA from top to bottom. Pixels are either opaque or completely empty.
    std::vector<uint8_t> const& getPixels() const { return m_pixels; }

private:
    using Palette = std::array<uint32_t, 256>;

    struct Frame {
        size_t data = 0;
        int left = 0;
        int top = 0;
        int width = 0;
        int height = 0;
        size_t colors = 0;
        int colorCount = 0;
        bool interlaced = false;
        int disposal = 0;
        int transparent = -1;
        float delay = 0.1f;
    };

    std::vector<uint8_t> m_data;
    std::vector<Frame> m_frames;
    std::vector<uint8_t> m_pixels;
    std::vector<uint8_t> m_saved;
    size_t m_index = 0;
    int m_width = 0;
    int m_height = 0;

    // Reading past the end gives zeros.
    int byteAt(size_t pos) const { return pos < m_data.size() ? m_data[pos] : 0; }
    int shortAt(size_t pos) const { return this->byteAt(pos) | this->byteAt(pos + 1) << 8; }

    // Returns the position behind a chain of data blocks.
    size_t skipBlocks(size_t pos) const {
        while (int const size = this->byteAt(pos)) pos += size + 1;
        return pos + 1;
    }

    bool findFrames() {
        if (!matches(m_data) || m_data.size() < 13) return false;
        m_width = this->shortAt(6);
        m_height = this->shortAt(8);
        size_t pos = 13;
        size_t const globalColors = pos;
        int const globalCount = this->byteAt(10) & 0x80 ? 2 << (this->byteAt(10) & 7) : 0;
        pos += globalCount * 3;

        Frame frame;
        while (pos < m_data.size()) {
            int const type = this->byteAt(pos++);
            if (type == 0x21) {
                // Only the block with timing and transparency matters.
                if (this->byteAt(pos) == 0xF9 && this->byteAt(pos + 1) >= 4) {
                    int const flags = this->byteAt(pos + 2);
                    int const delay = this->shortAt(pos + 3);
                    frame.disposal = flags >> 2 & 7;
                    frame.transparent = flags & 1 ? this->byteAt(pos + 5) : -1;
                    // Browsers slow down GIFs without a sensible speed too.
                    frame.delay = delay < 2 ? 0.1f : delay / 100.f;
                }
                pos = this->skipBlocks(pos + 1);
            }
            else if (type == 0x2C) {
                int const flags = this->byteAt(pos + 8);
                frame.left = this->shortAt(pos);
                frame.top = this->shortAt(pos + 2);
                frame.width = this->shortAt(pos + 4);
                frame.height = this->shortAt(pos + 6);
                frame.interlaced = flags & 0x40;
                frame.colors = globalColors;
                frame.colorCount = globalCount;
                pos += 9;
                if (flags & 0x80) {
                    frame.colors = pos;
                    frame.colorCount = 2 << (flags & 7);
                    pos += frame.colorCount * 3;
                }
                frame.data = pos;
                if (pos + 1 < m_data.size() && size_t(frame.width) * frame.height <= MAX_PIXELS) m_frames.push_back(frame);
                pos = this->skipBlocks(pos + 1);
                frame = {};
            }
            else break;
        }
        if (m_frames.empty()) return false;

        if (!m_width || !m_height) {
            m_width = m_frames[0].left + m_frames[0].width;
            m_height = m_frames[0].top + m_frames[0].height;
        }
        size_t const size = size_t(m_width) * m_height;
        if (!size || size > MAX_PIXELS) return false;
        m_pixels.resize(size * 4);
        return true;
    }

    // Cleans up after a frame before the next one is drawn.
    void dispose(Frame const& frame) {
        if (frame.disposal == 3) {
            if (!m_saved.empty()) m_pixels = m_saved;
        }
        else if (frame.disposal == 2) {
            int const right = std::min(m_width, frame.left + frame.width);
            int const bottom = std::min(m_height, frame.top + frame.height);
            if (frame.left >= right) return;
            for (int y = frame.top; y < bottom; y++) {
                std::memset(&m_pixels[(size_t(y) * m_width + frame.left) * 4], 0, (right - frame.left) * size_t(4));
            }
        }
    }

    void draw(Frame const& frame) {
        Palette palette {};
        for (int i = 0; i < 256; i++) {
            size_t const pos = frame.colors + i * 3;
            uint8_t const color[4] = {
                uint8_t(i < frame.colorCount ? this->byteAt(pos) : 0),
                uint8_t(i < frame.colorCount ? this->byteAt(pos + 1) : 0),
                uint8_t(i < frame.colorCount ? this->byteAt(pos + 2) : 0),
                255,
            };
            std::memcpy(&palette[i], color, 4);
        }

        int x = 0;
        int y = 0;
        int pass = 0;
        size_t left = size_t(frame.width) * frame.height;
        auto const put = [&](uint8_t index) {
            if (!left) return false;
            left--;
            int const canvasX = frame.left + x;
            int const canvasY = frame.top + y;
            if (index != frame.transparent && canvasX < m_width && canvasY < m_height) {
                std::memcpy(&m_pixels[(size_t(canvasY) * m_width + canvasX) * 4], &palette[index], 4);
            }
            if (++x < frame.width) return true;
            x = 0;
            if (!frame.interlaced) {
                y++;
                return true;
            }
            // Every 8th row, the rows in the middle of those, and so on.
            constexpr int START[] = { 0, 4, 2, 1 };
            constexpr int STEP[] = { 8, 8, 4, 2 };
            y += STEP[pass];
            while (y >= frame.height && pass < 3) y = START[++pass];
            return true;
        };
        this->unpack(frame.data, put);
    }

    // Calls the function with every pixel until it returns false.
    template <class F>
    void unpack(size_t pos, F const& put) const {
        constexpr int MAX_CODES = 4096;
        int const firstSize = this->byteAt(pos++);
        if (firstSize < 1 || firstSize > 8) return;

        std::array<uint16_t, MAX_CODES> before;
        std::array<uint8_t, MAX_CODES> last;
        std::array<uint8_t, MAX_CODES + 1> text;
        int const clear = 1 << firstSize;
        for (int i = 0; i < clear; i++) last[i] = uint8_t(i);

        int size = firstSize + 1;
        int next = clear + 2;
        int previous = -1;
        uint8_t first = 0;
        uint32_t bits = 0;
        int bitCount = 0;
        int blockLeft = 0;

        while (true) {
            while (bitCount < size) {
                if (!blockLeft) {
                    blockLeft = this->byteAt(pos++);
                    if (!blockLeft) return;
                }
                if (pos >= m_data.size()) return;
                bits |= uint32_t(m_data[pos++]) << bitCount;
                bitCount += 8;
                blockLeft--;
            }
            int code = bits & ((1 << size) - 1);
            bits >>= size;
            bitCount -= size;

            if (code == clear) {
                size = firstSize + 1;
                next = clear + 2;
                previous = -1;
                continue;
            }
            if (code == clear + 1) return;
            if (previous < 0) {
                if (code > clear) return;
                first = uint8_t(code);
                previous = code;
                if (!put(first)) return;
                continue;
            }

            int const current = code;
            int length = 0;
            if (code >= next) {
                if (code > next) return;
                text[length++] = first;
                code = previous;
            }
            // Codes only ever point to smaller ones, so this ends.
            while (code >= clear) {
                text[length++] = last[code];
                code = before[code];
            }
            first = uint8_t(code);
            text[length++] = first;
            if (next < MAX_CODES) {
                before[next] = uint16_t(previous);
                last[next] = first;
                next++;
                if (next == 1 << size && size < 12) size++;
            }
            previous = current;
            while (length) {
                if (!put(text[--length])) return;
            }
        }
    }
};

// Keeps the next frame ready on its own thread, so the game never has to wait for it.
class GifPlayer {
public:
    explicit GifPlayer(Gif gif)
      : m_width(gif.getWidth()), m_height(gif.getHeight()), m_animated(gif.getFrameCount() > 1),
        m_gif(std::move(gif)), m_thread([this](std::stop_token stop) { this->run(stop); }) {}

    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }
    bool isAnimated() const { return m_animated; }

    // Swaps in the next frame if it is ready.
    bool take(std::vector<uint8_t>& pixels, float& delay) {
        {
            std::lock_guard lock(m_mutex);
            if (!m_ready) return false;
            pixels.swap(m_next);
            delay = m_delay;
            m_ready = false;
        }
        m_wake.notify_one();
        return true;
    }

private:
    int const m_width;
    int const m_height;
    bool const m_animated;
    Gif m_gif;
    std::mutex m_mutex;
    std::condition_variable_any m_wake;
    std::vector<uint8_t> m_next;
    float m_delay = 0.f;
    bool m_ready = false;
    // Has to be the last one, so that it stops before the rest is gone.
    std::jthread m_thread;

    void run(std::stop_token stop) {
        std::vector<uint8_t> pixels;
        while (!stop.stop_requested()) {
            float const delay = m_gif.next();
            pixels = m_gif.getPixels();

            std::unique_lock lock(m_mutex);
            m_next.swap(pixels);
            m_delay = delay;
            m_ready = true;
            if (!m_wake.wait(lock, stop, [this] { return !m_ready; })) return;
        }
    }
};

}
