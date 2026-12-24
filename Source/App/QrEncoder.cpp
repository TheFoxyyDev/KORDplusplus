#include "QrCode.h"
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <algorithm>

// A small QR code encoder (byte mode, error correction level M, versions 1-10: up to 213 bytes),
// written from the QR specification, for systems without one built in (Windows). macOS uses
// Core Image instead (QrCode.mm); the tests check this one on every system.
namespace mixchive::qr
{
    namespace
    {
        // Level M, indexed by version (0 unused).
        constexpr int eccPerBlock[] = { -1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26 };
        constexpr int numBlocks[]   = { -1,  1,  1,  1,  2,  2,  4,  4,  4,  5,  5 };

        int rawDataModules (int ver)
        {
            int result = (16 * ver + 128) * ver + 64;
            if (ver >= 2)
            {
                int numAlign = ver / 7 + 2;
                result -= (25 * numAlign - 10) * numAlign - 55;
                if (ver >= 7) result -= 36;
            }
            return result;
        }

        int dataCodewords (int ver)   { return rawDataModules (ver) / 8 - eccPerBlock[ver] * numBlocks[ver]; }

        uint8_t gfMultiply (uint8_t x, uint8_t y)
        {
            int z = 0;
            for (int i = 7; i >= 0; --i)
            {
                z = (z << 1) ^ ((z >> 7) * 0x11D);
                z ^= ((y >> i) & 1) * x;
            }
            return (uint8_t) z;
        }

        std::vector<uint8_t> rsDivisor (int degree)
        {
            std::vector<uint8_t> result ((size_t) degree, 0);
            result.back() = 1;
            uint8_t root = 1;
            for (int i = 0; i < degree; ++i)
            {
                for (size_t j = 0; j < result.size(); ++j)
                {
                    result[j] = gfMultiply (result[j], root);
                    if (j + 1 < result.size()) result[j] ^= result[j + 1];
                }
                root = gfMultiply (root, 0x02);
            }
            return result;
        }

        std::vector<uint8_t> rsRemainder (const std::vector<uint8_t>& data, const std::vector<uint8_t>& divisor)
        {
            std::vector<uint8_t> result (divisor.size(), 0);
            for (auto b : data)
            {
                auto factor = (uint8_t) (b ^ result[0]);
                result.erase (result.begin());
                result.push_back (0);
                for (size_t i = 0; i < result.size(); ++i)
                    result[i] ^= gfMultiply (divisor[i], factor);
            }
            return result;
        }

        struct Grid
        {
            int size;
            std::vector<std::vector<bool>> dark, function;
            explicit Grid (int s) : size (s), dark ((size_t) s, std::vector<bool> ((size_t) s, false)), function (dark) {}
            void set (int x, int y, bool d)   { dark[(size_t) y][(size_t) x] = d; function[(size_t) y][(size_t) x] = true; }
        };

        void drawFinder (Grid& g, int cx, int cy)
        {
            for (int dy = -4; dy <= 4; ++dy)
                for (int dx = -4; dx <= 4; ++dx)
                {
                    int x = cx + dx, y = cy + dy;
                    if (x < 0 || y < 0 || x >= g.size || y >= g.size) continue;
                    int dist = std::max (std::abs (dx), std::abs (dy));
                    g.set (x, y, dist != 2 && dist != 4);
                }
        }

        void drawAlignment (Grid& g, int cx, int cy)
        {
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    g.set (cx + dx, cy + dy, std::max (std::abs (dx), std::abs (dy)) != 1);
        }

        std::vector<int> alignmentPositions (int ver, int size)
        {
            if (ver == 1) return {};
            int numAlign = ver / 7 + 2;
            int step = (ver * 4 + numAlign * 2 + 1) / (numAlign * 2 - 2) * 2;
            std::vector<int> result;
            for (int i = 0, pos = size - 7; i < numAlign - 1; ++i, pos -= step)
                result.insert (result.begin(), pos);
            result.insert (result.begin(), 6);
            return result;
        }

        void drawFormat (Grid& g, int mask)
        {
            int data = (0 << 3) | mask;   // level M = 0b00
            int rem = data;
            for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
            int bits = ((data << 10) | rem) ^ 0x5412;
            auto bit = [bits] (int i) { return ((bits >> i) & 1) != 0; };
            for (int i = 0; i <= 5; ++i) g.set (8, i, bit (i));
            g.set (8, 7, bit (6));
            g.set (8, 8, bit (7));
            g.set (7, 8, bit (8));
            for (int i = 9; i < 15; ++i) g.set (14 - i, 8, bit (i));
            for (int i = 0; i < 8; ++i) g.set (g.size - 1 - i, 8, bit (i));
            for (int i = 8; i < 15; ++i) g.set (8, g.size - 15 + i, bit (i));
            g.set (8, g.size - 8, true);
        }

        void drawVersion (Grid& g, int ver)
        {
            if (ver < 7) return;
            int rem = ver;
            for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
            long bits = ((long) ver << 12) | rem;
            for (int i = 0; i < 18; ++i)
            {
                bool b = ((bits >> i) & 1) != 0;
                int a = g.size - 11 + i % 3, c = i / 3;
                g.set (a, c, b);
                g.set (c, a, b);
            }
        }

        bool maskBit (int mask, int x, int y)
        {
            switch (mask)
            {
                case 0: return (x + y) % 2 == 0;
                case 1: return y % 2 == 0;
                case 2: return x % 3 == 0;
                case 3: return (x + y) % 3 == 0;
                case 4: return (x / 3 + y / 2) % 2 == 0;
                case 5: return x * y % 2 + x * y % 3 == 0;
                case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
                default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
            }
        }

        void applyMask (Grid& g, int mask)
        {
            for (int y = 0; y < g.size; ++y)
                for (int x = 0; x < g.size; ++x)
                    if (! g.function[(size_t) y][(size_t) x] && maskBit (mask, x, y))
                        g.dark[(size_t) y][(size_t) x] = ! g.dark[(size_t) y][(size_t) x];
        }

        // A simplified penalty (runs, 2x2 blocks, balance): any mask is valid, this just picks an easy one to read.
        long penalty (const Grid& g)
        {
            long p = 0;
            for (int pass = 0; pass < 2; ++pass)
                for (int a = 0; a < g.size; ++a)
                {
                    int run = 1;
                    for (int b = 1; b < g.size; ++b)
                    {
                        bool cur  = pass == 0 ? g.dark[(size_t) a][(size_t) b]     : g.dark[(size_t) b][(size_t) a];
                        bool prev = pass == 0 ? g.dark[(size_t) a][(size_t) b - 1] : g.dark[(size_t) b - 1][(size_t) a];
                        if (cur == prev) { if (++run == 5) p += 3; else if (run > 5) p += 1; }
                        else run = 1;
                    }
                }
            int darkCount = 0;
            for (int y = 0; y < g.size; ++y)
                for (int x = 0; x < g.size; ++x)
                {
                    darkCount += g.dark[(size_t) y][(size_t) x] ? 1 : 0;
                    if (x + 1 < g.size && y + 1 < g.size)
                    {
                        bool c = g.dark[(size_t) y][(size_t) x];
                        if (c == g.dark[(size_t) y][(size_t) x + 1] && c == g.dark[(size_t) y + 1][(size_t) x] && c == g.dark[(size_t) y + 1][(size_t) x + 1])
                            p += 3;
                    }
                }
            int total = g.size * g.size;
            int k = (std::abs (darkCount * 20 - total * 10) + total - 1) / total - 1;
            return p + std::max (0, k) * 10;
        }
    }

    std::vector<std::vector<bool>> encode (const juce::String& text)
    {
        std::vector<uint8_t> bytes (text.toRawUTF8(), text.toRawUTF8() + text.getNumBytesAsUTF8());

        int ver = 1;
        for (; ver <= 10; ++ver)
        {
            int countBits = ver <= 9 ? 8 : 16;
            if (4 + countBits + 8 * (int) bytes.size() <= dataCodewords (ver) * 8) break;
        }
        if (ver > 10) return {};

        // Data bits: byte mode, length, the bytes, terminator, padding.
        std::vector<bool> bits;
        auto put = [&bits] (int value, int count) { for (int i = count - 1; i >= 0; --i) bits.push_back (((value >> i) & 1) != 0); };
        put (0x4, 4);
        put ((int) bytes.size(), ver <= 9 ? 8 : 16);
        for (auto b : bytes) put (b, 8);
        int capacity = dataCodewords (ver) * 8;
        put (0, std::min (4, capacity - (int) bits.size()));
        put (0, (8 - (int) bits.size() % 8) % 8);
        for (int pad = 0xEC; (int) bits.size() < capacity; pad ^= 0xEC ^ 0x11) put (pad, 8);

        std::vector<uint8_t> data (bits.size() / 8, 0);
        for (size_t i = 0; i < bits.size(); ++i)
            if (bits[i]) data[i >> 3] |= (uint8_t) (1 << (7 - (i & 7)));

        // Error correction, split into blocks and interleaved.
        int blocksN = numBlocks[ver], eccLen = eccPerBlock[ver];
        int raw = rawDataModules (ver) / 8;
        int shortBlocks = blocksN - raw % blocksN, shortLen = raw / blocksN;
        auto divisor = rsDivisor (eccLen);
        std::vector<std::vector<uint8_t>> blocks;
        for (int i = 0, k = 0; i < blocksN; ++i)
        {
            int len = shortLen - eccLen + (i < shortBlocks ? 0 : 1);
            std::vector<uint8_t> dat (data.begin() + k, data.begin() + k + len);
            k += len;
            auto ecc = rsRemainder (dat, divisor);
            if (i < shortBlocks) dat.push_back (0);
            dat.insert (dat.end(), ecc.begin(), ecc.end());
            blocks.push_back (dat);
        }
        std::vector<uint8_t> all;
        for (size_t i = 0; i < blocks[0].size(); ++i)
            for (size_t j = 0; j < blocks.size(); ++j)
                if (i != (size_t) (shortLen - eccLen) || (int) j >= shortBlocks)
                    all.push_back (blocks[j][i]);

        // Function patterns, then the data in the zig-zag order.
        int size = ver * 4 + 17;
        Grid base (size);
        for (int i = 0; i < size; ++i) { base.set (6, i, i % 2 == 0); base.set (i, 6, i % 2 == 0); }
        drawFinder (base, 3, 3);
        drawFinder (base, size - 4, 3);
        drawFinder (base, 3, size - 4);
        auto align = alignmentPositions (ver, size);
        for (size_t i = 0; i < align.size(); ++i)
            for (size_t j = 0; j < align.size(); ++j)
                if (! ((i == 0 && j == 0) || (i == 0 && j == align.size() - 1) || (i == align.size() - 1 && j == 0)))
                    drawAlignment (base, align[i], align[j]);
        drawFormat (base, 0);
        drawVersion (base, ver);

        size_t bit = 0;
        for (int right = size - 1; right >= 1; right -= 2)
        {
            if (right == 6) right = 5;
            for (int vert = 0; vert < size; ++vert)
                for (int j = 0; j < 2; ++j)
                {
                    int x = right - j;
                    bool upward = ((right + 1) & 2) == 0;
                    int y = upward ? size - 1 - vert : vert;
                    if (! base.function[(size_t) y][(size_t) x] && bit < all.size() * 8)
                    {
                        base.dark[(size_t) y][(size_t) x] = ((all[bit >> 3] >> (7 - (bit & 7))) & 1) != 0;
                        ++bit;
                    }
                }
        }

        // Pick the mask that reads best.
        Grid best = base;
        long bestPenalty = -1;
        for (int mask = 0; mask < 8; ++mask)
        {
            Grid g = base;
            applyMask (g, mask);
            drawFormat (g, mask);
            auto p = penalty (g);
            if (bestPenalty < 0 || p < bestPenalty) { bestPenalty = p; best = g; }
        }
        return best.dark;
    }

    juce::Image toImage (const std::vector<std::vector<bool>>& modules)
    {
        if (modules.empty()) return {};
        auto n = (int) modules.size();
        juce::Image img (juce::Image::ARGB, n + 2, n + 2, true);   // a 1-module white border, like Core Image's
        img.clear (img.getBounds(), juce::Colours::white);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (modules[(size_t) y][(size_t) x])
                    img.setPixelAt (x + 1, y + 1, juce::Colours::black);
        return img;
    }
}

#if ! JUCE_MAC
namespace mixchive
{
    juce::Image makeQrCode (const juce::String& text)   { return qr::toImage (qr::encode (text)); }
}
#endif
