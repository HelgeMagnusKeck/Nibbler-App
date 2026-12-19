#include "Font.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fontconfig/fontconfig.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/logging/LogCategories.h"
#include "core/utils/Paths.h"
#include "core/utils/Resources.h"
#include "core/utils/StringUtils.h"
#include "platform/Renderer.h"
#include "theme/PlatformStyle.h"

#include <imgui.h>
#include <imgui_freetype.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H
#include FT_TRUETYPE_TABLES_H

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <optional>

namespace nibbler {

namespace {

// One family the design names, and the file it is found in. A file may be
// a collection (faceIndex picks the face) or a variable font (the weight
// picks the named instance).
struct Candidate {
    const char* familyName;
    const char* path;
};

#ifdef _WIN32
// Windows 11's interface font, Segoe UI Variable -- a variable font whose
// optical size follows the text's, as DirectWrite draws it -- and Segoe UI
// before it.
const Candidate kUiCandidates[] = {
    { "Segoe UI Variable", "C:/Windows/Fonts/SegUIVar.ttf" },
    { "Segoe UI", "C:/Windows/Fonts/segoeui.ttf" },
};
// The monospaced face, for a console's text: Windows Terminal's, and the
// one Windows had before it.
const Candidate kMonoCandidates[] = {
    { "Cascadia Mono", "C:/Windows/Fonts/CascadiaMono.ttf" },
    { "Consolas", "C:/Windows/Fonts/consola.ttf" },
};
// The fallback faces for the scripts the interface faces lack, in the order
// a glyph is looked for in them.
const char* const kFallbackPaths[] = {
    "C:/Windows/Fonts/msyh.ttc",
    "C:/Windows/Fonts/meiryo.ttc",
    "C:/Windows/Fonts/malgun.ttf",
    "C:/Windows/Fonts/leelawui.ttf",
    "C:/Windows/Fonts/segoeui.ttf",
    "C:/Windows/Fonts/Nirmala.ttf",
    "C:/Windows/Fonts/seguisym.ttf",
};
#endif

// How much the glyph coverage is thickened.
//
// FreeType hands back the outline's plain coverage, where a system text
// stack darkens the stems on top of that so text on a dark background does
// not thin out. Without it the heavier weights come out lighter and softer
// than the system's own text -- most visibly on bold text, where the stems
// are wide enough to show the missing weight. On the same text it lifts the
// crisp core of a stem from 26.5% of the glyph's pixels to 31.1% and the
// mean ink contrast from 90 to 96. Past this it stops changing anything --
// the core is already saturated and only the coverage ramp is left.
//
// FreeType's artificial embolden is no substitute: it overshoots on stem
// width by a fifth and closes up the counters of o, e and a at 12px, which
// reads as a smudge rather than as weight.
constexpr float kStemDarkening = 1.6f;
// The same for subpixel glyphs (FontManager::subpixelText()), whose three
// coverages it thickens alike. Less: 1.6 saturates the channels at the
// stems' edges and the colour fringes come through strong; without any,
// 13 px text on the dark grounds reads thinner than the system's.
constexpr float kSubpixelStemDarkening = 1.3f;

#ifdef _WIN32
// The file names Windows uses for the heavier weights of a family: the
// base file with a suffix. Segoe UI ships one file per weight, and this is
// how the weight is found.
struct WeightFile {
    const char* base;
    int weight;
    const char* path;
};
const WeightFile kWeightFiles[] = {
    { "C:/Windows/Fonts/segoeui.ttf", 600, "C:/Windows/Fonts/seguisb.ttf" },
    { "C:/Windows/Fonts/segoeui.ttf", 700, "C:/Windows/Fonts/segoeuib.ttf" },
    { "C:/Windows/Fonts/segoeui.ttf", 500, "C:/Windows/Fonts/segoeui.ttf" },
};
#else
// The desktop's interface font, as Fontconfig finds it: GNOME's on Ubuntu
// (Ubuntu Sans since 24.04, Ubuntu before it), GNOME's own elsewhere, then
// whatever the system takes for sans-serif. A family is taken only where
// Fontconfig has that family itself, not a stand-in for it.
const char* const kUiFamilies[] = { "Ubuntu Sans", "Ubuntu", "Cantarell", "Noto Sans",
                                    "DejaVu Sans", "sans-serif" };
// The monospaced face for a console's text.
const char* const kMonoFamilies[] = { "Ubuntu Sans Mono", "Ubuntu Mono", "Noto Sans Mono",
                                      "DejaVu Sans Mono", "monospace" };
// The languages whose scripts the interface faces lack, for the fallback
// faces, in the order a glyph is looked for in them: Chinese, Japanese,
// Korean, Thai, Hindi, Arabic and Hebrew.
const char* const kFallbackLanguages[] = { "zh-cn", "ja", "ko", "th", "hi", "ar", "he" };

// A face Fontconfig found: its family, the file and the face in it.
struct SystemFont {
    std::string family;
    std::string path;
    int index = 0;
};

bool fontconfigReady()
{
    static const bool ready = FcInit() == FcTrue;
    return ready;
}

// The face Fontconfig matches to `family` at the CSS weight `weight`, for
// `language` where it is given. With `exact`, nothing where the face found
// is of another family -- a stand-in, which Fontconfig always has. A
// generic name (sans-serif, monospace) takes whatever it maps to.
std::optional<SystemFont> matchFont(const std::string& family, int weight, const char* language,
                                    bool exact)
{
    if (!fontconfigReady())
        return std::nullopt;
    FcPattern* pattern = FcPatternCreate();
    if (!family.empty())
        FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
    FcPatternAddInteger(pattern, FC_WEIGHT, FcWeightFromOpenType(weight));
    FcPatternAddInteger(pattern, FC_SLANT, FC_SLANT_ROMAN);
    FcPatternAddBool(pattern, FC_SCALABLE, FcTrue);
    if (language)
        FcPatternAddString(pattern, FC_LANG, reinterpret_cast<const FcChar8*>(language));
    FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    FcResult result = FcResultNoMatch;
    FcPattern* found = FcFontMatch(nullptr, pattern, &result);
    FcPatternDestroy(pattern);
    if (!found)
        return std::nullopt;
    std::optional<SystemFont> out;
    FcChar8* file = nullptr;
    FcChar8* name = nullptr;
    int index = 0;
    if (FcPatternGetString(found, FC_FILE, 0, &file) == FcResultMatch
        && FcPatternGetString(found, FC_FAMILY, 0, &name) == FcResultMatch) {
        FcPatternGetInteger(found, FC_INDEX, 0, &index);
        const std::string foundFamily = reinterpret_cast<const char*>(name);
        const bool generic = family == "sans-serif" || family == "monospace" || family.empty();
        if (!exact || generic || toLower(foundFamily) == toLower(family)) {
            // The face's own number, without the named instance Fontconfig
            // keeps in the high word: pickInFile() chooses the instance.
            out = SystemFont { foundFamily, reinterpret_cast<const char*>(file), index & 0xffff };
        }
    }
    FcPatternDestroy(found);
    return out;
}

// The first of `families` installed, at the regular weight.
std::vector<SystemFont> installedFonts(const char* const* families, size_t count)
{
    std::vector<SystemFont> out;
    for (size_t i = 0; i < count; ++i) {
        if (std::optional<SystemFont> font = matchFont(families[i], 400, nullptr, true)) {
            out.push_back(*font);
            break;
        }
    }
    return out;
}

// The family of each file installedFonts() found, by path, for weightFile():
// a family's heavier weights may be files of their own.
std::map<std::string, std::string>& familyOfFile()
{
    static std::map<std::string, std::string> families;
    return families;
}

// The file `weight` of the family whose regular file is `base` is read
// from, as Fontconfig has it: a file of its own for the weight (Ubuntu's
// Ubuntu-B.ttf), or the base itself where it is a variable font.
std::string weightFile(const std::string& base, int weight)
{
    const auto known = familyOfFile().find(base);
    if (known == familyOfFile().end())
        return base;
    const std::optional<SystemFont> font = matchFont(known->second, weight, nullptr, true);
    return font ? font->path : base;
}
#endif

#ifdef _WIN32
// The file `weight` of the family whose regular file is `base` is read
// from: the one kWeightFiles names for that weight. Where it names one
// that is not installed, the nearest weight it names that is, the base
// file counting as 400, so a DemiBold comes out Bold rather than Regular.
// The base file where it names none.
std::string weightFile(const std::string& base, int weight)
{
    bool named = false;
    for (const WeightFile& wf : kWeightFiles) {
        if (base != wf.base || wf.weight != weight)
            continue;
        if (Paths::isFile(wf.path))
            return wf.path;
        named = true;
    }
    if (!named)
        return base;

    std::string nearest = base;
    int nearestDistance = std::abs(weight - 400);
    for (const WeightFile& wf : kWeightFiles) {
        if (base != wf.base || wf.weight == weight)
            continue;
        const int distance = std::abs(weight - wf.weight);
        if (distance < nearestDistance && Paths::isFile(wf.path)) {
            nearest = wf.path;
            nearestDistance = distance;
        }
    }
    return nearest;
}
#endif

FT_Library ftLibrary()
{
    static FT_Library library = [] {
        FT_Library lib = nullptr;
        FT_Init_FreeType(&lib);
        return lib;
    }();
    return library;
}

// The CSS weight a face reports through its OS/2 table, or from its
// style name when it has none.
int faceWeight(FT_Face face)
{
    if (const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2)))
        if (os2->usWeightClass > 0)
            return os2->usWeightClass;
    const std::string style = face->style_name ? toLower(face->style_name) : "";
    if (style.find("bold") != std::string::npos) return 700;
    if (style.find("semibold") != std::string::npos || style.find("demibold") != std::string::npos) return 600;
    if (style.find("medium") != std::string::npos) return 500;
    return 400;
}

bool isItalic(FT_Face face)
{
    return (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0;
}

// Picks, inside one file, the face or named instance closest to `weight`
// among the upright ones. Returns false when the file cannot be opened.
bool pickInFile(const std::string& path, int weight, int* faceIndex, int* instanceIndex)
{
    FT_Face probe = nullptr;
    if (FT_New_Face(ftLibrary(), path.c_str(), 0, &probe) != 0)
        return false;
    const long faceCount = probe->num_faces;
    FT_Done_Face(probe);

    int bestFace = 0;
    int bestInstance = -1;
    int bestDistance = 100000;

    for (long f = 0; f < faceCount; ++f) {
        FT_Face face = nullptr;
        if (FT_New_Face(ftLibrary(), path.c_str(), f, &face) != 0)
            continue;

        const bool variable = (face->face_flags & FT_FACE_FLAG_MULTIPLE_MASTERS) != 0;
        if (variable) {
            FT_MM_Var* mm = nullptr;
            if (FT_Get_MM_Var(face, &mm) == 0 && mm) {
                int weightAxis = -1;
                for (unsigned a = 0; a < mm->num_axis; ++a) {
                    if (mm->axis[a].tag == FT_MAKE_TAG('w', 'g', 'h', 't'))
                        weightAxis = static_cast<int>(a);
                }
                for (unsigned i = 0; i < mm->num_namedstyles; ++i) {
                    const FT_Var_Named_Style& style = mm->namedstyle[i];
                    const int instanceWeight = weightAxis >= 0
                        ? static_cast<int>(style.coords[weightAxis] / 65536)
                        : 400;
                    // Named instances count from 1 in the face index's high
                    // word; 0 is the default instance.
                    bool italic = false;
                    // Some families name a condensed instance of every
                    // weight beside the normal one.
                    bool narrowed = false;
                    for (unsigned a = 0; a < mm->num_axis; ++a) {
                        if (mm->axis[a].tag == FT_MAKE_TAG('i', 't', 'a', 'l')
                            || mm->axis[a].tag == FT_MAKE_TAG('s', 'l', 'n', 't'))
                            italic = style.coords[a] != 0;
                        if (mm->axis[a].tag == FT_MAKE_TAG('w', 'd', 't', 'h'))
                            narrowed = style.coords[a] != mm->axis[a].def;
                    }
                    if (italic || narrowed)
                        continue;
                    const int distance = std::abs(instanceWeight - weight);
                    if (distance < bestDistance) {
                        bestDistance = distance;
                        bestFace = static_cast<int>(f);
                        bestInstance = static_cast<int>(i) + 1;
                    }
                }
                FT_Done_MM_Var(ftLibrary(), mm);
            }
        } else if (!isItalic(face)) {
            const int distance = std::abs(faceWeight(face) - weight);
            if (distance < bestDistance) {
                bestDistance = distance;
                bestFace = static_cast<int>(f);
                bestInstance = -1;
            }
        }
        FT_Done_Face(face);
    }

    *faceIndex = bestFace;
    *instanceIndex = bestInstance;
    return true;
}

// The font files are mapped rather than read: the pages are shared with
// every other process that has the same font open, and none of them is
// charged to this one as memory of its own.
//
// Returns the base address and writes the length, or null. A missing or
// unreadable file is not an error here -- the candidate is skipped and
// the next one tried.
#ifdef _WIN32
void* mapFontFile(const std::string& path, size_t* size)
{
    *size = 0;
    // Paths::toFsPath is how the rest of the toolkit widens a path for
    // the Windows API.
    const HANDLE file = ::CreateFileW(Paths::toFsPath(path).c_str(), GENERIC_READ,
                                      FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return nullptr;

    LARGE_INTEGER length {};
    if (!::GetFileSizeEx(file, &length) || length.QuadPart <= 0) {
        ::CloseHandle(file);
        return nullptr;
    }

    const HANDLE mapping = ::CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    ::CloseHandle(file);
    if (!mapping)
        return nullptr;

    void* view = ::MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    // The view holds the mapping open on its own.
    ::CloseHandle(mapping);
    if (!view)
        return nullptr;

    *size = static_cast<size_t>(length.QuadPart);
    return view;
}

void unmapFontFile(void* mapping)
{
    // A view knows its own length.
    ::UnmapViewOfFile(mapping);
}
#else
// The length of each mapping, which munmap() asks for.
std::map<void*, size_t>& mappedLengths()
{
    static std::map<void*, size_t> lengths;
    return lengths;
}

void* mapFontFile(const std::string& path, size_t* size)
{
    *size = 0;
    const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0)
        return nullptr;
    struct stat info {};
    if (::fstat(file, &info) != 0 || info.st_size <= 0) {
        ::close(file);
        return nullptr;
    }
    void* view = ::mmap(nullptr, static_cast<size_t>(info.st_size), PROT_READ, MAP_SHARED, file, 0);
    // The mapping holds the file open on its own.
    ::close(file);
    if (view == MAP_FAILED)
        return nullptr;
    *size = static_cast<size_t>(info.st_size);
    mappedLengths()[view] = *size;
    return view;
}

void unmapFontFile(void* mapping)
{
    const auto found = mappedLengths().find(mapping);
    if (found == mappedLengths().end())
        return;
    ::munmap(mapping, found->second);
    mappedLengths().erase(found);
}
#endif

} // namespace

FontManager& FontManager::instance()
{
    static FontManager manager;
    return manager;
}

bool FontManager::resolveFace(const std::vector<std::string>& candidates, int weight, FaceFile* out,
                              int* candidateIndex) const
{
    for (size_t index = 0; index < candidates.size(); ++index) {
        const std::string& path = candidates[index];
        if (!Paths::isFile(path))
            continue;

        // A separate file for this weight, where the family has one.
        const std::string file = weightFile(path, weight);

        int faceIndex = 0;
        int instanceIndex = -1;
        if (!pickInFile(file, weight, &faceIndex, &instanceIndex))
            continue;
        out->path = file;
        out->faceIndex = faceIndex;
        out->instanceIndex = instanceIndex;
        *candidateIndex = static_cast<int>(index);
        return true;
    }
    return false;
}

FontManager::~FontManager()
{
    shutdown();
}

void FontManager::shutdown()
{
    // The atlas reads from these right up until it is torn down, so they
    // are released last of all.
    for (auto& entry : m_fileData)
        if (entry.second.mapping)
            unmapFontFile(entry.second.mapping);
    m_fileData.clear();
    m_fallbacks.clear();
    for (Face& face : m_faces)
        face = Face();
    m_mono = Face();
    m_initialized = false;
    m_subpixel = false;
    m_density = 1.0f;
}

const FontManager::FileData* FontManager::fileBytes(const std::string& path)
{
    const auto found = m_fileData.find(path);
    if (found != m_fileData.end())
        return &found->second;

    // The atlas keeps the pointer (FontDataOwnedByAtlas is off), and a map
    // node stays where it is, so later reads cannot move it.
    FileData& data = m_fileData[path];

    // A resource is already in the image and stays for the run, so its
    // bytes are used where they lie.
    if (!path.empty() && path[0] == ':') {
        const std::string_view embedded = Resources::data(path);
        if (embedded.empty()) {
            m_fileData.erase(path);
            return nullptr;
        }
        data.bytes = reinterpret_cast<const unsigned char*>(embedded.data());
        data.size = embedded.size();
        return &data;
    }

    // Everything else is mapped from disk; see mapFontFile.
    size_t size = 0;
    void* mapped = mapFontFile(path, &size);
    if (!mapped) {
        m_fileData.erase(path);
        return nullptr;
    }
    data.bytes = static_cast<const unsigned char*>(mapped);
    data.size = size;
    data.mapping = mapped;
    return &data;
}

FontManager::Face FontManager::loadFace(const FaceFile& file, const char* debugName)
{
    Face face;

    ImFontAtlas* atlas = ImGui::GetIO().Fonts;

    const FileData* kept = fileBytes(file.path);
    if (!kept) {
        logWarning(lcAssets) << "cannot read font" << loggablePath(file.path);
        return face;
    }

    // Metrics from FreeType itself, for the em-to-line-height mapping.
    {
        FT_Face ft = nullptr;
        const long index = (file.instanceIndex >= 0 ? (static_cast<long>(file.instanceIndex) << 16) : 0)
                         | file.faceIndex;
        if (FT_New_Memory_Face(ftLibrary(), kept->bytes, static_cast<FT_Long>(kept->size), index,
                               &ft) == 0) {
            const float upem = static_cast<float>(ft->units_per_EM ? ft->units_per_EM : 1000);
            face.ascentPerEm = ft->ascender / upem;
            face.descentPerEm = -ft->descender / upem;
            face.lineHeightPerEm = face.ascentPerEm + face.descentPerEm;
            FT_Done_Face(ft);
        }
    }

    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.FontNo = (file.instanceIndex >= 0 ? (static_cast<ImU32>(file.instanceIndex) << 16) : 0u)
               | static_cast<ImU32>(file.faceIndex);
    // Light hinting -- the stems fitted to the pixel rows, left where the
    // outline puts them across -- or, for subpixel text, the same for an
    // LCD's subpixels, a coverage per colour channel.
    const ImGuiFreeTypeLoaderFlags hinting =
        m_subpixel ? ImGuiFreeTypeLoaderFlags_NibblerSubpixel : ImGuiFreeTypeLoaderFlags_LightHinting;
    const float darkening = m_subpixel ? kSubpixelStemDarkening : kStemDarkening;
    // Drawn at each size from the face's own optical design, as DirectWrite
    // draws Segoe UI Variable: the 'opsz' axis at the size, the size's
    // tracking, and unrounded advances. Without it small text at 1x comes
    // out narrower, its letters touching. A face with neither table only
    // keeps its advances unrounded.
    const ImGuiFreeTypeLoaderFlags flags = hinting | ImGuiFreeTypeLoaderFlags_NibblerOpticalSize;
    cfg.FontLoaderFlags = flags;
    cfg.RasterizerMultiply = darkening;
    std::snprintf(cfg.Name, sizeof(cfg.Name), "%s", debugName);
    face.font = atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(kept->bytes),
                                           static_cast<int>(kept->size), 0.0f, &cfg);

    // The fallbacks, merged in so a glyph the face lacks comes from the
    // next source rather than drawing as a box.
    for (const FaceFile& fallback : m_fallbacks) {
        const FileData* fb = fileBytes(fallback.path);
        if (!fb)
            continue;
        ImFontConfig merge;
        merge.FontDataOwnedByAtlas = false;
        merge.MergeMode = true;
        merge.FontNo = static_cast<ImU32>(fallback.faceIndex);
        merge.FontLoaderFlags = flags;
        merge.RasterizerMultiply = darkening;
        std::snprintf(merge.Name, sizeof(merge.Name), "fallback");
        atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(fb->bytes),
                                    static_cast<int>(fb->size), 0.0f, &merge);
    }

    return face;
}

void FontManager::initialize()
{
    if (m_initialized)
        return;
    m_initialized = true;

    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    atlas->SetFontLoader(ImGuiFreeType::GetFontLoader());

    // The renderer is up by now, and knows whether it can blend text per
    // channel and whether the system smooths its own text so; the glyphs
    // are rasterised to suit from the first one.
    m_subpixel = Renderer::subpixelTextAvailable();

#ifdef _WIN32
    for (const char* path : kFallbackPaths) {
        if (Paths::isFile(path))
            m_fallbacks.push_back({ path, 0, -1 });
    }
#else
    // A face for each script the interface face lacks, each file once.
    for (const char* language : kFallbackLanguages) {
        const std::optional<SystemFont> font = matchFont("sans-serif", 400, language, false);
        if (!font)
            continue;
        const bool listed = std::any_of(m_fallbacks.begin(), m_fallbacks.end(),
                                        [&](const FaceFile& f) { return f.path == font->path; });
        if (!listed)
            m_fallbacks.push_back({ font->path, font->index, -1 });
    }
#endif

    const int weights[4] = { 400, 500, 600, 700 };
    const char* weightNames[4] = { "Regular", "Medium", "DemiBold", "Bold" };

    // The first candidate installed, weight by weight.
    std::vector<std::string> paths;
#ifdef _WIN32
    for (const Candidate& candidate : kUiCandidates)
        paths.push_back(candidate.path);
#else
    const std::vector<SystemFont> uiFonts = installedFonts(kUiFamilies, std::size(kUiFamilies));
    for (const SystemFont& font : uiFonts) {
        familyOfFile()[font.path] = font.family;
        paths.push_back(font.path);
    }
#endif
    std::string familyName;
    for (int w = 0; w < 4; ++w) {
        FaceFile file;
        int candidate = -1;
        if (!resolveFace(paths, weights[w], &file, &candidate)) {
            logWarning(lcAssets) << "no interface font found; using ImGui's default";
            ImFontConfig cfg;
            m_faces[w].font = atlas->AddFontDefault(&cfg);
            continue;
        }
#ifdef _WIN32
        familyName = kUiCandidates[candidate].familyName;
#else
        familyName = uiFonts[static_cast<size_t>(candidate)].family;
#endif
        m_faces[w] = loadFace(file, format("ui %s", weightNames[w]).c_str());
        logDebug(lcAssets) << "ui" << weightNames[w] << "from" << loggablePath(file.path)
                           << "face" << file.faceIndex << "instance" << file.instanceIndex;
    }

    std::vector<std::string> monoPaths;
#ifdef _WIN32
    for (const Candidate& candidate : kMonoCandidates)
        monoPaths.push_back(candidate.path);
#else
    const std::vector<SystemFont> monoFonts = installedFonts(kMonoFamilies, std::size(kMonoFamilies));
    for (const SystemFont& font : monoFonts) {
        familyOfFile()[font.path] = font.family;
        monoPaths.push_back(font.path);
    }
#endif
    FaceFile monoFile;
    int monoCandidate = -1;
    if (resolveFace(monoPaths, 400, &monoFile, &monoCandidate))
        m_mono = loadFace(monoFile, "mono Regular");

    logInfo(lcAssets) << "fonts:" << familyName << uiPixelSize() << "px with"
                      << m_fallbacks.size() << "fallback faces;"
#ifdef _WIN32
                      << (m_mono.font ? kMonoCandidates[monoCandidate].familyName : "no")
#else
                      << (m_mono.font ? monoFonts[static_cast<size_t>(monoCandidate)].family.c_str() : "no")
#endif
                      << "monospaced";
}

const FontManager::Face& FontManager::face(Font::Weight weight) const
{
    switch (weight) {
    case Font::Weight::Normal:   return m_faces[0];
    case Font::Weight::Medium:   return m_faces[1];
    case Font::Weight::DemiBold: return m_faces[2];
    case Font::Weight::Bold:     return m_faces[3];
    }
    return m_faces[0];
}

const FontManager::Face& FontManager::face(const Font& font) const
{
    return font.monospace && m_mono.font ? m_mono : face(font.weight);
}

int FontManager::uiPixelSize() const
{
    return defaultBodyFontSize();
}

ImFont* FontManager::imFont(Font::Weight weight) const
{
    return face(weight).font;
}

ImFont* FontManager::imFont(const Font& font) const
{
    return face(font).font;
}

void FontManager::setPixelDensity(float density)
{
    if (density <= 0.0f)
        return;
    m_density = density;

    const auto apply = [density](ImFont* font) {
        if (font)
            font->CurrentRasterizerDensity = density;
    };
    for (const Face& face : m_faces)
        apply(face.font);
    apply(m_mono.font);
}

float FontManager::imSize(const Font& font) const
{
    const float em = std::round(static_cast<float>(font.pixelSize) * m_density) / m_density;
    return em * face(font).lineHeightPerEm;
}

int FontManager::ascent(const Font& font) const
{
    return static_cast<int>(std::ceil(font.pixelSize * face(font).ascentPerEm));
}

int FontManager::descent(const Font& font) const
{
    return static_cast<int>(std::ceil(font.pixelSize * face(font).descentPerEm));
}

// ---------------------------------------------------------------------
// FontMetrics
// ---------------------------------------------------------------------

FontMetrics::FontMetrics(const Font& font)
{
    const FontManager& manager = FontManager::instance();
    m_imFont = manager.imFont(font);
    m_imSize = manager.imSize(font);
    m_ascent = manager.ascent(font);
    m_descent = manager.descent(font);
}

float FontMetrics::renderAscent() const
{
    if (!m_imFont)
        return static_cast<float>(m_ascent);
    const ImFontBaked* baked = m_imFont->GetFontBaked(m_imSize);
    return baked ? baked->Ascent : static_cast<float>(m_ascent);
}

float FontMetrics::renderDescent() const
{
    if (!m_imFont)
        return static_cast<float>(m_descent);
    const ImFontBaked* baked = m_imFont->GetFontBaked(m_imSize);
    // ImGui keeps the descent as a negative offset from the baseline.
    return baked ? -baked->Descent : static_cast<float>(m_descent);
}

float FontMetrics::capCenter() const
{
    if (!m_imFont)
        return 0.0f;
    ImFontBaked* baked = m_imFont->GetFontBaked(m_imSize);
    if (!baked)
        return 0.0f;
    const ImFontGlyph* glyph = baked->FindGlyph('H');
    // Y0 and Y1 are the glyph box's top and bottom, both counted down
    // from the drawing position -- the ascent line, not the baseline.
    return glyph ? (glyph->Y0 + glyph->Y1) / 2.0f : 0.0f;
}

float FontMetrics::lowercaseCenter() const
{
    if (!m_imFont)
        return 0.0f;
    ImFontBaked* baked = m_imFont->GetFontBaked(m_imSize);
    if (!baked)
        return 0.0f;
    const ImFontGlyph* glyph = baked->FindGlyph('x');
    return glyph ? (glyph->Y0 + glyph->Y1) / 2.0f : 0.0f;
}

float FontMetrics::opticalLift() const
{
    const float caps = capCenter();
    const float lowercase = lowercaseCenter();
    if (caps <= 0.0f || lowercase <= 0.0f)
        return 0.0f;
    return std::max(0.0f, (lowercase - caps) / 2.0f);
}

float FontMetrics::horizontalAdvanceF(const std::string& text) const
{
    if (!m_imFont || text.empty())
        return 0.0f;
    return m_imFont->CalcTextSizeA(m_imSize, FLT_MAX, 0.0f, text.c_str(), text.c_str() + text.size()).x;
}

int FontMetrics::horizontalAdvance(const std::string& text) const
{
    return static_cast<int>(std::ceil(horizontalAdvanceF(text)));
}

std::string FontMetrics::elidedText(const std::string& text, int width) const
{
    if (horizontalAdvanceF(text) <= width)
        return text;
    static const std::string ellipsis = "\xE2\x80\xA6";
    const float ellipsisWidth = horizontalAdvanceF(ellipsis);
    const std::vector<std::string> chars = utf8Characters(text);
    std::string out;
    float used = 0;
    for (const std::string& ch : chars) {
        const float advance = horizontalAdvanceF(ch);
        if (used + advance + ellipsisWidth > width)
            break;
        out += ch;
        used += advance;
    }
    return out + ellipsis;
}

} // namespace nibbler
