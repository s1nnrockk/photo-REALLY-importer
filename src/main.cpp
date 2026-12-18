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

        int created = 0;
        auto layer = editor->m_editorLayer;
        const float originX = 120.f;
        const float originY = 120.f;

        // Merge short horizontal runs of visually similar colors. Each run
        // receives the weighted average of its source cells, not a coarse
        // fixed color bucket, so subtle shades remain visible.
        for (int y = 0; y < gridH && created < MAX_OBJECTS; ++y) {
            int x = 0;

            while (x < gridW && created < MAX_OBJECTS) {
                const Pixel first = pixels[static_cast<size_t>(y * gridW + x)];
                if (isTransparent(first)) {
                    ++x;
                    continue;
                }

                uint64_t sumR = 0, sumG = 0, sumB = 0;
                int run = 0;
                int next = x;

                while (next < gridW) {
                    const Pixel candidate =
                        pixels[static_cast<size_t>(y * gridW + next)];

                    if (isTransparent(candidate) ||
                        colorDistance(first, candidate) > MERGE_COLOR_DISTANCE) {
                        break;
                    }

                    sumR += candidate.r;
                    sumG += candidate.g;
                    sumB += candidate.b;
                    ++run;
                    ++next;
                }

                if (run == 0) {
                    ++x;
                    continue;
                }

                const Pixel merged{
                    static_cast<uint8_t>(sumR / run),
                    static_cast<uint8_t>(sumG / run),
                    static_cast<uint8_t>(sumB / run),
                    255
                };

                auto object = GameObject::createWithKey(BLOCK_OBJECT_ID);
                if (object) {
                    object->setPosition({
                        originX + (x + run / 2.f) * CELL_SIZE,
                        originY + (gridH - y - 0.5f) * CELL_SIZE
                    });
                    object->setScaleX(static_cast<float>(run));

                    // Set the Geometry Dash object color itself, not just
                    // the temporary Cocos sprite tint.
                    object->setObjectColor({merged.r, merged.g, merged.b});
                    object->updateObjectEditorColor();

                    layer->addToSection(object);
                    layer->updateObjectSection(object);
                    object->setVisible(true);
                    ++created;
                }

                x = next;
            }
        }

        FLAlertLayer::create(
            "Photo Importer",
            fmt::format(
                "Imported image as {} editable objects.\n\n"
                "Color sampling: full RGB + area averaging. "
                "Similar neighboring shades are gently merged to save objects.",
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
