#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace geode::prelude;

namespace {
    constexpr int MAX_SIDE = 22;
    constexpr int MAX_OBJECTS = 350;
    constexpr float CELL_SIZE = 30.f;
    constexpr int BLOCK_OBJECT_ID = 1;

    struct Pixel {
        uint8_t r, g, b;
    };

    Pixel quantize(const uint8_t* p) {
        // Reduce color noise so nearby colors share a palette.
        return Pixel{
            static_cast<uint8_t>((p[0] / 32) * 32),
            static_cast<uint8_t>((p[1] / 32) * 32),
            static_cast<uint8_t>((p[2] / 32) * 32)
        };
    }

    bool same(Pixel a, Pixel b) {
        return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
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
        const auto* data = image->getData();\n        const int channels = image->getBitPerPixel() / 8;

        if (!data || sourceW <= 0 || sourceH <= 0 || (channels != 3 && channels != 4)) {
            image->release();
            showImportError("The selected image is empty or unsupported.");
            return;
        }

        const float aspect = static_cast<float>(sourceW) / static_cast<float>(sourceH);
        int gridW = MAX_SIDE;
        int gridH = MAX_SIDE;
        if (aspect >= 1.f) gridH = std::max(1, static_cast<int>(MAX_SIDE / aspect));
        else gridW = std::max(1, static_cast<int>(MAX_SIDE * aspect));

        while (gridW * gridH > MAX_OBJECTS) {
            if (gridW >= gridH) --gridW;
            else --gridH;
        }

        std::vector<Pixel> pixels(static_cast<size_t>(gridW * gridH));
        for (int y = 0; y < gridH; ++y) {
            for (int x = 0; x < gridW; ++x) {
                const int sx = std::clamp((x * sourceW) / gridW, 0, sourceW - 1);
                const int sy = std::clamp((y * sourceH) / gridH, 0, sourceH - 1);
                const size_t offset = (static_cast<size_t>(sy) * sourceW + sx) * 4;
                pixels[static_cast<size_t>(y * gridW + x)] = quantize(data + offset);
            }
        }
        image->release();

        // Merge horizontal neighbors with the same quantized color into one
        // stretched block, reducing the number of placed editor objects.
        int created = 0;
        auto layer = editor->m_editorLayer;
        const float originX = 120.f;
        const float originY = 120.f;

        for (int y = 0; y < gridH && created < MAX_OBJECTS; ++y) {
            int x = 0;
            while (x < gridW && created < MAX_OBJECTS) {
                const Pixel color = pixels[static_cast<size_t>(y * gridW + x)];
                int run = 1;
                while (x + run < gridW &&
                       same(color, pixels[static_cast<size_t>(y * gridW + x + run)])) {
                    ++run;
                }

                auto object = GameObject::createWithKey(BLOCK_OBJECT_ID);
                if (object) {
                    object->setPosition({
                        originX + (x + (run / 2.f)) * CELL_SIZE,
                        originY + (gridH - y - 0.5f) * CELL_SIZE
                    });
                    object->setScaleX(static_cast<float>(run));
                    object->setColor({ color.r, color.g, color.b });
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
            fmt::format("Imported image as {} editable objects.\n\nThe image was simplified to keep the level lightweight.", created),
            "Nice!"
        )->show();
    }

    void chooseImage(EditorUI* editor) {
        async::spawn(
            file::pick(file::PickMode::OpenFile, file::FilePickOptions{
                .filters = {
                    file::FilePickOptions::Filter{
                        .description = "Images",
                        .files = { "*.png", "*.jpg", "*.jpeg", "*.bmp" }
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
        menu->setPosition({ 0.f, 0.f });
        menu->setZOrder(999);

        auto button = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Import Image", "goldFont.fnt", "GJ_button_01.png", 0.8f),
            this,
            menu_selector(PhotoImporterEditorUI::onImportImage)
        );
        button->setID("photo-importer-button"_spr);
        button->setPosition({ 95.f, CCDirector::get()->getWinSize().height - 35.f });
        menu->addChild(button);
        this->addChild(menu);
        return true;
    }

    void onImportImage(CCObject*) {
        chooseImage(this);
    }
};
