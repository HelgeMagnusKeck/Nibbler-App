#pragma once

#include <map>
#include <string>
#include <vector>

struct ImFont;

namespace nibbler {

// A font as the widgets ask for it: the interface face at a pixel size and
// a weight -- or, for a console's text, the system's monospaced face, at
// its regular weight only.
//
// `pixelSize` is the em size in logical pixels. The manager maps it onto
// ImGui's line-height sizing per face.
struct Font {
    enum class Weight { Normal = 400, Medium = 500, DemiBold = 600, Bold = 700 };

    int pixelSize = 13;
    Weight weight = Weight::Normal;
    bool monospace = false;

    Font() = default;
    explicit Font(int pixelSize_, Weight weight_ = Weight::Normal)
        : pixelSize(pixelSize_), weight(weight_) {}
};

// Text measurements for a Font.
class FontMetrics
{
public:
    explicit FontMetrics(const Font& font);

    // ascent + descent, in whole pixels: the height text is laid out to.
    int height() const { return m_ascent + m_descent; }

    // The box the glyphs are really drawn into, unrounded.
    //
    // ascent() and descent() round up on their own, so height() can
    // stand a pixel and a half taller than the box ImGui bakes -- 13
    // against 11.5 for 10px text. Text is laid out to the rounded box but
    // not centred in it: the extra height is all below the glyphs and
    // would lift them off the middle.
    float renderAscent() const;
    float renderDescent() const;
    float renderHeight() const { return renderAscent() + renderDescent(); }
    // How far below the drawing position the middle of a capital sits,
    // measured off the face's own 'H'.
    //
    // ImGui puts the ascent line at the position it is given and a
    // glyph's box is an offset from that line, so this is where the eye
    // finds the text's middle -- which is not the middle of
    // renderHeight(): the ascent carries the face's internal leading,
    // three quarters of a pixel more above the capitals than the
    // descent leaves below the baseline for the UI face at 14. Zero
    // where the face has no 'H' to measure.
    float capCenter() const;
    // The same for a lowercase letter, off the face's 'x': lower than
    // capCenter(), and where most of a mixed-case word's ink is. Zero where
    // the face has no 'x'.
    float lowercaseCenter() const;
    // How far to lift a mixed-case line that drawText() centres on its
    // capitals so it looks level with an icon centred beside it: half the
    // way from the capitals' middle to the lowercase letters' middle,
    // where most of its ink is. Centred on the capitals alone, the
    // lowercase body sat about a pixel below the icon's middle.
    float opticalLift() const;

    int horizontalAdvance(const std::string& text) const;
    float horizontalAdvanceF(const std::string& text) const;

    // `text` cut to fit `width`, with an ellipsis at the end if it had to
    // be cut.
    std::string elidedText(const std::string& text, int width) const;

    // The font as ImGui draws it: the face and the size the em size maps
    // to in line-height terms.
    ImFont* imFont() const { return m_imFont; }
    float imSize() const { return m_imSize; }

private:
    ImFont* m_imFont = nullptr;
    float m_imSize = 0;
    int m_ascent = 0;
    int m_descent = 0;
};

// Loads the faces the design uses and hands out ImFonts for them.
//
// The face is the system's own: Segoe UI Variable on Windows 11, Segoe UI
// where that is missing. Each weight is its own face -- a named instance of
// the variable font, a separate file of Segoe UI's otherwise -- so a
// DemiBold reads as DemiBold rather than being synthesised.
//
// Every face is followed by Windows' fallback fonts for the scripts the
// interface faces lack (CJK, Arabic, Thai, Devanagari), merged in so a
// missing glyph comes from the next source rather than drawing as a box.
class FontManager
{
public:
    ~FontManager();

    static FontManager& instance();

    // Loads every face. Called once after the ImGui context exists.
    void initialize();
    // Lets go of the faces and their files once the atlas they were loaded
    // into is gone with ImGui's context (Application's destructor), so the
    // next Application loads its own rather than drawing with the last
    // one's.
    void shutdown();

    // The ImFont for a weight, and for a font, the monospaced face
    // included. Never null after initialize().
    ImFont* imFont(Font::Weight weight) const;
    ImFont* imFont(const Font& font) const;

    // The resolution glyphs are rasterised at, as a multiple of the
    // logical pixel: 1.5 at 150 % display scaling.
    //
    // ImGui sets this itself for the font it is drawing with, out of the
    // viewport the current ImGui window sits on. Nothing here draws
    // through ImGui's font stack -- Painter calls ImFont::RenderText
    // directly -- so every font would keep the 1.0 it was created with,
    // the glyphs would be baked at half the resolution they are shown
    // at, and every stem would come out spread across two half-covered
    // pixels. Set once per window from that window's framebuffer scale.
    void setPixelDensity(float density);

    // ImGui's size for `font` -- its em size scaled to the face's line
    // height, which is what ImGui's FreeType loader sizes by. The em is
    // made a whole number of device pixels first: at a fractional display
    // scale an odd size is otherwise half a pixel's em -- 11 at 150 % is
    // 16.5 -- which hinting cannot fit stems to, and small text came out
    // soft and uneven. At a whole scale every size stays as it is.
    //
    // ImGui bakes a size rounded to a whole pixel and draws the bake
    // scaled to the size asked for.
    float imSize(const Font& font) const;

    // Ascent and descent of `font`, each rounded up to a whole pixel.
    int ascent(const Font& font) const;
    int descent(const Font& font) const;

    // Whether the glyphs carry a coverage per colour channel, for subpixel
    // text -- where the renderer can blend them so and the system smooths
    // its own text by subpixel (ClearType). Such text has to be drawn
    // through the renderer's text shader, as subpixel or as greyscale text:
    // plain ImGui drawing would tint its edges. See Painter::drawText().
    bool subpixelText() const { return m_subpixel; }

    // The interface font's size in pixels: defaultBodyFontSize(), 14 as
    // Windows 11 sets its body text.
    int uiPixelSize() const;

private:
    FontManager() = default;

    struct Face {
        ImFont* font = nullptr;
        // (ascender - descender) / unitsPerEm, from the face's metrics.
        float lineHeightPerEm = 1.2f;
        float ascentPerEm = 0.9f;
        float descentPerEm = 0.3f;
    };

    struct FaceFile {
        std::string path;
        int faceIndex = 0;        // index in a collection
        int instanceIndex = -1;   // named instance of a variable font, or -1
    };

    // Loads one face plus the fallback sources into an ImFont.
    Face loadFace(const FaceFile& file, const char* debugName);
    // The bytes of a font file, read once and kept for the atlas: the
    // weights of a family share a file, and every face merges the same
    // fallbacks, which run to some hundred megabytes between them. Null
    // when the file cannot be read.
    //
    // Mapped, never copied. The atlas rasterises glyphs straight out of
    // these bytes for as long as the process runs, so they cannot be let
    // go -- but a mapping costs no heap: the pages are the file's own,
    // shared with every other process reading the same font and thrown
    // out under pressure rather than swapped. Copied, they would hold
    // around 110MB of dirty memory for the life of the application.
    struct FileData {
        const unsigned char* bytes = nullptr;
        size_t size = 0;
        void* mapping = nullptr;   // to unmap; null when the bytes are not ours
    };
    const FileData* fileBytes(const std::string& path);
    // Finds the file and instance for a candidate list and weight.
    bool resolveFace(const std::vector<std::string>& candidates, int weight, FaceFile* out,
                     int* candidateIndex) const;

    const Face& face(Font::Weight weight) const;
    const Face& face(const Font& font) const;

    Face m_faces[4];     // Normal, Medium, DemiBold, Bold
    // Cascadia Mono, Consolas before it; the regular interface face where
    // neither is installed.
    Face m_mono;
    std::map<std::string, FileData> m_fileData;   // by path; kept alive for the atlas
    std::vector<FaceFile> m_fallbacks;
    bool m_initialized = false;
    // See subpixelText().
    bool m_subpixel = false;
    // The last setPixelDensity(), which imSize() rounds the em to.
    float m_density = 1.0f;
};

} // namespace nibbler
