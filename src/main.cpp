#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {
    // The grid remains deliberately small; color quality is improved by
    // averaging each source region and keeping full 8-bit RGB values.
    constexpr int MAX_SIDE = 22;
    constexpr int MAX_OBJECTS = 350;
    constexpr float CELL_SIZE = 30.f;
    constexpr int BLOCK_OBJECT_ID = 1;

    // Neighboring cells are merged only when their colors are very close.
    // Lower values preserve more color detail; higher values reduce objects.
    constexpr float MERGE_COLOR_DISTANCE = 13.f;

    struct Pixel {
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        uint8_t a = 255;
    };

    bool isTransparent(const Pixel& p) {
        return p.a < 24;
    }

    // Weighted RGB distance approximates visual sensitivity better than
    // treating red, green and blue as equally noticeable.
    float colorDistance(const Pixel& a, const Pixel& b) {
        const float dr = static_cast<float>(a.r) - b.r;
        const float dg = static_cast<float>(a.g) - b.g;
        const float db = static_cast<float>(a.b) - b.b;
        return std::sqrt(0.30f * dr * dr + 0.59f * dg * dg + 0.11f * db * db);
    }

    struct ColorBox {
        std::vector<Pixel> colors;
    };

    int channelValue(const Pixel& p, int channel) {
        if (channel == 0) return p.r;
        if (channel == 1) return p.g;
        return p.b;
    }

    Pixel paletteAverage(const std::vector<Pixel>& colors) {
        uint64_t r = 0, g = 0, b = 0;
        for (const auto& p : colors) {
            r += p.r;
            g += p.g;
            b += p.b;
        }
        const auto count = std::max<size_t>(1, colors.size());
        return Pixel{
            static_cast<uint8_t>(r / count),
            static_cast<uint8_t>(g / count),
            static_cast<uint8_t>(b / count),
            255
        };
    }

    std::vector<Pixel> buildSmartPalette(
        const std::vector<Pixel>& pixels,
        size_t maxColors
    ) {
        ColorBox initial;
        for (const auto& p : pixels) {
            if (!isTransparent(p)) initial.colors.push_back(p);
        }
        if (initial.colors.empty()) return {};
        if (initial.colors.size() <= maxColors) return initial.colors;

        std::vector<ColorBox> boxes;
        boxes.push_back(std::move(initial));

        while (boxes.size() < maxColors) {
            size_t bestBox = boxes.size();
            int bestRange = -1;
            int bestChannel = 0;

            for (size_t i = 0; i < boxes.size(); ++i) {
                if (boxes[i].colors.size() < 2) continue;
                int minV[3] = {255, 255, 255};
                int maxV[3] = {0, 0, 0};

                for (const auto& p : boxes[i].colors) {
                    for (int c = 0; c < 3; ++c) {
                        const int v = channelValue(p, c);
                        minV[c] = std::min(minV[c], v);
                        maxV[c] = std::max(maxV[c], v);
                    }
                }

                for (int c = 0; c < 3; ++c) {
                    const int range = maxV[c] - minV[c];
                    if (range > bestRange) {
                        bestRange = range;
                        bestBox = i;
                        bestChannel = c;
                    }
                }
            }

            if (bestBox == boxes.size() || bestRange <= 0) break;

            auto colors = std::move(boxes[bestBox].colors);
            std::sort(colors.begin(), colors.end(),
                [bestChannel](const Pixel& a, const Pixel& b) {
                    return channelValue(a, bestChannel) <
                           channelValue(b, bestChannel);
                });

            const size_t middle = colors.size() / 2;
            ColorBox left, right;
            left.colors.assign(colors.begin(), colors.begin() + middle);
            right.colors.assign(colors.begin() + middle, colors.end());

            boxes[bestBox] = std::move(left);
            boxes.push_back(std::move(right));
        }

        std::vector<Pixel> palette;
        palette.reserve(boxes.size());
        for (const auto& box : boxes) {
            if (!box.colors.empty()) palette.push_back(paletteAverage(box.colors));
        }
        return palette;
    }

    int nearestPaletteColor(float r, float g, float b,
                            const std::vector<Pixel>& palette) {
        int best = 0;
        float bestDistance = 1e30f;

        for (size_t i = 0; i < palette.size(); ++i) {
            const float dr = r - palette[i].r;
            const float dg = g - palette[i].g;
            const float db = b - palette[i].b;
            const float distance =
                0.30f * dr * dr + 0.59f * dg * dg + 0.11f * db * db;
            if (distance < bestDistance) {
                bestDistance = distance;
                best = static_cast<int>(i);
            }
        }
        return best;
    }

    std::vector<int> mapToPalette(
        const std::vector<Pixel>& pixels,
        int width,
        int height,
        const std::vector<Pixel>& palette
    ) {
        std::vector<int> indices(pixels.size(), -1);
        if (palette.empty()) return indices;

        // Floyd-Steinberg error diffusion keeps gradients looking smooth even
        // though the imported level uses a compact, reusable color palette.
        std::vector<float> workR(pixels.size());
        std::vector<float> workG(pixels.size());
        std::vector<float> workB(pixels.size());

        for (size_t i = 0; i < pixels.size(); ++i) {
            workR[i] = pixels[i].r;
            workG[i] = pixels[i].g;
            workB[i] = pixels[i].b;
        }

        auto spread = [&](int x, int y, float er, float eg, float eb, float factor) {
            if (x < 0 || y < 0 || x >= width || y >= height) return;
            const size_t at = static_cast<size_t>(y * width + x);
            if (isTransparent(pixels[at])) return;
            workR[at] += er * factor;
            workG[at] += eg * factor;
            workB[at] += eb * factor;
        };

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const size_t at = static_cast<size_t>(y * width + x);
                if (isTransparent(pixels[at])) continue;

                const float r = std::clamp(workR[at], 0.f, 255.f);
                const float g = std::clamp(workG[at], 0.f, 255.f);
                const float b = std::clamp(workB[at], 0.f, 255.f);
                const int selected = nearestPaletteColor(r, g, b, palette);
                indices[at] = selected;

                const Pixel& chosen = palette[static_cast<size_t>(selected)];
                const float er = r - chosen.r;
                const float eg = g - chosen.g;
                const float eb = b - chosen.b;

                spread(x + 1, y,     er, eg, eb, 7.f / 16.f);
                spread(x - 1, y + 1, er, eg, eb, 3.f / 16.f);
                spread(x,     y + 1, er, eg, eb, 5.f / 16.f);
                spread(x + 1, y + 1, er, eg, eb, 1.f / 16.f);
            }
        }
        return indices;
    }

    Pixel averageRegion(
        const uint8_t* data,
        int channels,
        int sourceW,
        int sourceH,
        int x0,
        int y0,
        int x1,
        int y1
    ) {
        uint64_t red = 0, green = 0, blue = 0, alpha = 0, count = 0;

        // Average all source pixels covered by this output cell. This avoids
        // aliasing and preserves gradients much better than taking one pixel.
        for (int sy = y0; sy < y1; ++sy) {
            for (int sx = x0; sx < x1; ++sx) {
                const size_t offset =
                    (static_cast<size_t>(sy) * sourceW + sx) * channels;
                const uint8_t a = channels == 4 ? data[offset + 3] : 255;
                if (a < 24) continue;

                red += data[offset];
                green += data[offset + 1];
                blue += data[offset + 2];
                alpha += a;
                ++count;
            }
        }

        if (count == 0) return Pixel{0, 0, 0, 0};

        return Pixel{
            static_cast<uint8_t>(red / count),
            static_cast<uint8_t>(green / count),
            static_cast<uint8_t>(blue / count),
            static_cast<uint8_t>(alpha / count)
        };
    }

    void showImportError(const std::string& message) {
        FLAlertLayer::create("Photo Importer", message, "OK")->show();
    }

    void importImage(EditorUI* editor, const asp::fs::Path& path) {
        if (!editor || !editor->m_editorLayer) return;

        auto image = new cocos2d::CCImage();
        if (!image->initWithImageFile(path.string().c_str(), true)) {
            image->release();
            showImportError("Couldn't read this image. Try a PNG or JPG file.");
            return;
        }

        const int sourceW = static_cast<int>(image->getWidth());
        const int sourceH = static_cast<int>(image->getHeight());
        const auto* data = image->getData();
        const int channels = image->getBitPerPixel() / 8;

        if (!data || sourceW <= 0 || sourceH <= 0 ||
            (channels != 3 && channels != 4)) {
            image->release();
            showImportError("The selected image is empty or has an unsupported color format.");
            return;
        }

        const float aspect = static_cast<float>(sourceW) /
                             static_cast<float>(sourceH);
        int gridW = MAX_SIDE;
        int gridH = MAX_SIDE;

        if (aspect >= 1.f) {
            gridH = std::max(1, static_cast<int>(std::round(MAX_SIDE / aspect)));
        } else {
            gridW = std::max(1, static_cast<int>(std::round(MAX_SIDE * aspect)));
        }

        while (gridW * gridH > MAX_OBJECTS) {
            if (gridW >= gridH) --gridW;
            else --gridH;
        }

        std::vector<Pixel> pixels(static_cast<size_t>(gridW * gridH));

        for (int y = 0; y < gridH; ++y) {
            const int y0 = (y * sourceH) / gridH;
            const int y1 = std::max(y0 + 1, ((y + 1) * sourceH) / gridH);

            for (int x = 0; x < gridW; ++x) {
                const int x0 = (x * sourceW) / gridW;
                const int x1 = std::max(x0 + 1, ((x + 1) * sourceW) / gridW);

                pixels[static_cast<size_t>(y * gridW + x)] =
                    averageRegion(data, channels, sourceW, sourceH,
                                  x0, y0, std::min(x1, sourceW),
                                  std::min(y1, sourceH));
            }
        }

        image->release();

        constexpr size_t SMART_PALETTE_SIZE = 24;
        const auto palette = buildSmartPalette(pixels, SMART_PALETTE_SIZE);
        const auto paletteIndices = mapToPalette(pixels, gridW, gridH, palette);

        int created = 0;
        auto layer = editor->m_editorLayer;
        const float originX = 120.f;
        const float originY = 120.f;

        // Only combine adjacent cells that were assigned the exact same
        // palette entry. This preserves palette boundaries and avoids muddy
        // averaging between unrelated colors.
        for (int y = 0; y < gridH && created < MAX_OBJECTS; ++y) {
            int x = 0;
            while (x < gridW && created < MAX_OBJECTS) {
                const size_t at = static_cast<size_t>(y * gridW + x);
                const int paletteIndex = paletteIndices[at];

                if (paletteIndex < 0) {
                    ++x;
                    continue;
                }

                int run = 1;
                while (x + run < gridW &&
                       paletteIndices[static_cast<size_t>(y * gridW + x + run)] == paletteIndex) {
                    ++run;
                }

                const Pixel color = palette[static_cast<size_t>(paletteIndex)];
                auto object = GameObject::createWithKey(BLOCK_OBJECT_ID);
                if (object) {
                    object->setPosition({
                        originX + (x + run / 2.f) * CELL_SIZE,
                        originY + (gridH - y - 0.5f) * CELL_SIZE
                    });
                    object->setScaleX(static_cast<float>(run));
                    object->setObjectColor({color.r, color.g, color.b});
                    object->updateObjectEditorColor();

                    layer->addToSection(object);
                    layer->updateObjectSection(object);
                    object->setVisible(true);
                    ++created;
                }

                x += run;
            }
        }

        FLAlertLayer::create(
            "Photo Importer",
            fmt::format(
                "Imported image as {} editable objects.\n\n"
                "Smart palette: {} colors with gradient dithering. "
                "Area averaging and palette-aware merging are enabled.", created, palette.size(),
                created
            ),
            "Nice!"
        )->show();
    }

    void chooseImage(EditorUI* editor) {
        async::spawn(
            file::pick(file::PickMode::OpenFile, file::FilePickOptions{
                .filters = {
                    file::FilePickOptions::Filter{
                        .description = "Images",
                        .files = {"*.png", "*.jpg", "*.jpeg", "*.bmp"}
                    }
                }
            }),
            [editor](Result<std::optional<asp::fs::Path>> result) {
                if (!result.isOk()) {
                    showImportError("File selection failed: " + result.unwrapErr());
                    return;
                }

                auto selected = std::move(result).unwrap();
                if (!selected.has_value()) return;
                importImage(editor, selected.value());
            }
        );
    }
}

class $modify(PhotoImporterEditorUI, EditorUI) {
    bool init(LevelEditorLayer* editorLayer) {
        if (!EditorUI::init(editorLayer)) return false;

        auto menu = CCMenu::create();
        menu->setID("photo-importer-menu"_spr);
        menu->setPosition({0.f, 0.f});
        menu->setZOrder(999);

        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Import Image", "goldFont.fnt", "GJ_button_01.png", 0.8f),
            this,
            menu_selector(PhotoImporterEditorUI::onImportImage)
        );
        button->setID("photo-importer-button"_spr);
        button->setPosition({
            95.f,
            CCDirector::get()->getWinSize().height - 35.f
        });

        menu->addChild(button);
        this->addChild(menu);
        return true;
    }

    void onImportImage(CCObject*) {
        chooseImage(this);
    }
};
