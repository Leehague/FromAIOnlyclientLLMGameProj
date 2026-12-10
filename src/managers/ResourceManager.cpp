#include "managers/ResourceManager.h"
#include "managers/DataManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

static void CollectUtf8Codepoints(const std::string& utf8, std::set<int>& outSet) {
    const char* ptr = utf8.c_str();
    const char* end = ptr + utf8.size();
    while (ptr < end) {
        int bytes = 0;
        int cp = GetCodepointNext(ptr, &bytes);
        if (bytes <= 0) break;
        if (cp >= 32) {
            outSet.insert(cp);
        }
        ptr += bytes;
    }
}

void ResourceManager::CreateFallbackTexture() {
    Image img = GenImageChecked(32, 32, 8, 8, MAGENTA, BLACK);
    m_fallbackTex = LoadTextureFromImage(img);
    SetTextureFilter(m_fallbackTex, TEXTURE_FILTER_POINT);
    UnloadImage(img);
    m_hasFallback = true;
}

bool ResourceManager::LoadArtMapping(const std::string& mappingRelPath) {
    const auto& vfs = GameManager::Get().Vfs();
    std::string mappingText;
    if (!vfs.ReadText(mappingRelPath, mappingText)) {
        std::cerr << "[ResourceManager] Cannot read art mapping file: " << mappingRelPath << "\n";
        return false;
    }
    std::istringstream file(mappingText);

    m_missingCount = 0;
    std::string line;
    while (std::getline(file, line)) {
        // Trim leading whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos || line[start] == '#') continue;

        std::istringstream iss(line.substr(start));
        int artId = 0;
        std::string relPath;
        if (!(iss >> artId >> relPath)) continue;

        m_artPaths[artId] = relPath;
        std::vector<uint8_t> bytes;
        if (vfs.ReadBytes(relPath, bytes) && !bytes.empty()) {
            std::string ext = fs::path(relPath).extension().string();
            if (ext.empty()) ext = ".png";
            Image img = LoadImageFromMemory(ext.c_str(), bytes.data(), static_cast<int>(bytes.size()));
            Texture2D tex{};
            if (img.data != nullptr) {
                tex = LoadTextureFromImage(img);
                UnloadImage(img);
            }
            if (tex.id != 0) {
                SetTextureFilter(tex, TEXTURE_FILTER_POINT);
                m_textures[artId] = tex;
            } else {
                ++m_missingCount;
                std::cerr << "[ResourceManager] Failed to decode texture ID " << artId << ": " << relPath << "\n";
            }
        } else {
            ++m_missingCount;
            std::cerr << "[ResourceManager] Missing texture file for ID " << artId << ": " << relPath << "\n";
        }
    }

    std::cout << "[ResourceManager] Loaded " << m_textures.size() << " textures from "
              << mappingRelPath << " (missing: " << m_missingCount << ")\n";
    return !m_artPaths.empty();
}

static bool FontHasRealGlyph(const Font& font, int codepoint) {
    if (font.glyphs == nullptr || font.recs == nullptr || font.glyphCount <= 0) return false;
    int idx = GetGlyphIndex(font, codepoint);
    if (idx < 0 || idx >= font.glyphCount) return false;
    if (font.glyphs[idx].value != codepoint) return false;
    // Verify the glyph actually rasterized to a non-empty bitmap (not blank/missing)
    return (font.recs[idx].width > 1.0f && font.recs[idx].height > 1.0f);
}

static bool IsLoadedCustomFontValid(const Font& font, const std::vector<int>& requiredProbeCps) {
    const Font defaultFont = GetFontDefault();
    if (font.texture.id == 0 || font.texture.id == defaultFont.texture.id) return false;
    if (font.glyphs == nullptr || font.recs == nullptr || font.glyphCount <= 95) return false;
    for (int cp : requiredProbeCps) {
        if (!FontHasRealGlyph(font, cp)) return false;
    }
    return true;
}

void ResourceManager::LoadUIFont() {
    const auto& data = GameManager::Get().Data();
    m_loadedCodepoints.clear();
    // Basic ASCII printable characters
    for (int c = 32; c <= 126; ++c) m_loadedCodepoints.insert(c);

    // Automatically collect EVERY glyph used across all loaded data/*.json files
    // (including data/strings.json, items, monsters, bosses, npcs, quests, maps, tiles, player, ui_layout)
    CollectUtf8Codepoints(data.GetAllLoadedJsonText(), m_loadedCodepoints);
    CollectUtf8Codepoints(data.GetFontExtraGlyphs(), m_loadedCodepoints);
    // Also collect any remote UTF-8 Korean glyphs from manifest.json update notices / patch notes
    CollectUtf8Codepoints(GameManager::Get().GetPatchResult().GetDisplayGlyphText(), m_loadedCodepoints);

    std::vector<int> codepoints(m_loadedCodepoints.begin(), m_loadedCodepoints.end());
    m_loadedFontSize = data.GetFontSize();
    m_customFontLoaded = false;

    const Font defaultFont = GetFontDefault();
    std::vector<int> uiProbe;
    {
        std::set<int> tmp;
        CollectUtf8Codepoints(data.GetText("window.title"), tmp);
        for (int cp : tmp) {
            if (cp > 127) {
                uiProbe.push_back(cp);
                if (uiProbe.size() >= 4) break;
            }
        }
    }

    for (const auto& candidate : data.GetFontCandidates()) {
        if (!fs::exists(candidate)) continue;
        Font f = LoadFontEx(candidate.c_str(), m_loadedFontSize, codepoints.data(), static_cast<int>(codepoints.size()));
        if (IsLoadedCustomFontValid(f, uiProbe)) {
            m_font = f;
            GenTextureMipmaps(&m_font.texture);
            SetTextureFilter(m_font.texture, TEXTURE_FILTER_TRILINEAR);
            m_customFontLoaded = true;
            m_loadedFontPath = candidate;
            std::cout << "[ResourceManager] Loaded font from data/strings.json config: " << candidate
                      << " (" << codepoints.size() << " glyphs, size " << m_loadedFontSize << "px)\n";
            break;
        } else if (f.texture.id != 0 && f.texture.id != defaultFont.texture.id) {
            UnloadFont(f);
        }
    }

    if (!m_customFontLoaded) {
        m_font = defaultFont;
    }

    // Collect every Hanja/Hangul codepoint used in skills.json cast_glyph AND separated data/dosul_chants.json
    // into a lean, dedicated Dosul calligraphy codepoint set + verification probe!
    std::set<int> dosulCpSet;
    for (int c = 32; c <= 126; ++c) dosulCpSet.insert(c);
    std::vector<int> dosulProbe;
    {
        std::set<int> probeSet;
        for (const auto& sk : data.GetAllSkills()) {
            if (!sk.castGlyph.empty()) {
                CollectUtf8Codepoints(sk.castGlyph, probeSet);
            }
        }
        for (const auto& ch : data.GetAllDosulChants()) {
            if (!ch.ringHanja.empty())          CollectUtf8Codepoints(ch.ringHanja, probeSet);
            if (!ch.verticalLeftHanja.empty())  CollectUtf8Codepoints(ch.verticalLeftHanja, probeSet);
            if (!ch.verticalRightHanja.empty()) CollectUtf8Codepoints(ch.verticalRightHanja, probeSet);
            if (!ch.sealHanja.empty())          CollectUtf8Codepoints(ch.sealHanja, probeSet);
        }
        for (int cp : probeSet) {
            if (cp > 32) {
                dosulCpSet.insert(cp);
                if (cp > 127) dosulProbe.push_back(cp);
            }
        }
    }
    std::vector<int> dosulCodepoints(dosulCpSet.begin(), dosulCpSet.end());

    // Load dedicated serif/calligraphy TTF/OTF font for dynamic Hanja/Hangul Dosul glyphs & chants
    m_dosulFontLoaded = false;
    m_loadedDosulFontSize = std::max(24, data.GetDosulFontSize());
    for (const auto& candidate : data.GetDosulFontCandidates()) {
        if (!fs::exists(candidate)) continue;
        Font f = LoadFontEx(candidate.c_str(), m_loadedDosulFontSize, dosulCodepoints.data(), static_cast<int>(dosulCodepoints.size()));
        if (IsLoadedCustomFontValid(f, dosulProbe)) {
            m_dosulFont = f;
            GenTextureMipmaps(&m_dosulFont.texture);
            SetTextureFilter(m_dosulFont.texture, TEXTURE_FILTER_TRILINEAR);
            m_dosulFontLoaded = true;
            m_loadedDosulFontPath = candidate;
            std::cout << "[ResourceManager] Loaded Dosul glyph font: " << candidate
                      << " (" << dosulCodepoints.size() << " dedicated glyphs, verified " << dosulProbe.size()
                      << " Hanja/Dosul glyphs, size " << m_loadedDosulFontSize << "px)\n";
            break;
        } else {
            std::cerr << "[ResourceManager] Skipped incompatible Dosul font candidate: " << candidate << "\n";
            if (f.texture.id != 0 && f.texture.id != defaultFont.texture.id) {
                UnloadFont(f);
            }
        }
    }
}

void ResourceManager::EnsureGlyphsForText(const std::string& utf8Text) {
    if ((!m_customFontLoaded || m_loadedFontPath.empty()) && (!m_dosulFontLoaded || m_loadedDosulFontPath.empty())) return;
    if (utf8Text.empty()) return;
    size_t before = m_loadedCodepoints.size();
    CollectUtf8Codepoints(utf8Text, m_loadedCodepoints);
    if (m_loadedCodepoints.size() == before) return;

    const Font defaultFont = GetFontDefault();
    std::vector<int> codepoints(m_loadedCodepoints.begin(), m_loadedCodepoints.end());
    if (m_customFontLoaded && !m_loadedFontPath.empty()) {
        Font newFont = LoadFontEx(m_loadedFontPath.c_str(), m_loadedFontSize, codepoints.data(), static_cast<int>(codepoints.size()));
        if (newFont.texture.id != 0 && newFont.texture.id != defaultFont.texture.id) {
            UnloadFont(m_font);
            m_font = newFont;
            GenTextureMipmaps(&m_font.texture);
            SetTextureFilter(m_font.texture, TEXTURE_FILTER_TRILINEAR);
        }
    }
    if (m_dosulFontLoaded && !m_loadedDosulFontPath.empty()) {
        Font newDosul = LoadFontEx(m_loadedDosulFontPath.c_str(), m_loadedDosulFontSize, codepoints.data(), static_cast<int>(codepoints.size()));
        if (newDosul.texture.id != 0 && newDosul.texture.id != defaultFont.texture.id) {
            UnloadFont(m_dosulFont);
            m_dosulFont = newDosul;
            GenTextureMipmaps(&m_dosulFont.texture);
            SetTextureFilter(m_dosulFont.texture, TEXTURE_FILTER_TRILINEAR);
        }
    }
}

void ResourceManager::LoadEquipmentShaders() {
    if (!IsWindowReady()) return;
    static const char* kPaletteSwapFrag = R"(
#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;

uniform int uSwapArmor;
uniform vec3 uRobeMid;
uniform vec3 uRobeHi;
uniform vec3 uRobeDark;
uniform vec3 uSashCol;

uniform int uSwapSlash;
uniform vec3 uSlashTint;

out vec4 finalColor;

vec3 rgb2hsv(vec3 c) {
    vec4 K = vec4(0.0, -1.0 / 3.0, 2.0 / 3.0, -1.0);
    vec4 p = mix(vec4(c.bg, K.wz), vec4(c.gb, K.xy), step(c.b, c.g));
    vec4 q = mix(vec4(p.xyw, c.r), vec4(c.r, p.yzx), step(p.x, c.r));
    float d = q.x - min(q.w, q.y);
    float e = 1.0e-5;
    return vec3(abs(q.z + (q.w - q.y) / (6.0 * d + e)), d / (q.x + e), q.x);
}

void main() {
    vec4 texel = texture(texture0, fragTexCoord);
    if (texel.a < 0.01) {
        finalColor = vec4(0.0);
        return;
    }
    vec3 rgb = texel.rgb;
    vec3 hsv = rgb2hsv(rgb);

    if (uSwapArmor == 1) {
        // HSV Hue-Band 1: Blue Joseon Dopo Robe (hue 190..260 deg -> 0.53..0.72)
        // Smoothly preserves multi-tone shading & folds across high-res AI / HD-2D sprites
        if (hsv.x >= 0.53 && hsv.x <= 0.72 && hsv.y >= 0.24 && hsv.z >= 0.14) {
            float t = clamp((hsv.z - 0.26) / 0.62, 0.0, 1.0);
            vec3 mapped = (t < 0.5)
                ? mix(uRobeDark, uRobeMid, t * 2.0)
                : mix(uRobeMid, uRobeHi, (t - 0.5) * 2.0);
            rgb = mapped;
        }
        // HSV Hue-Band 2: Rich Crimson Waist Sash (hue < 20 deg or > 332 deg, high saturation so warm skin is untouched)
        else if ((hsv.x <= 0.055 || hsv.x >= 0.92) && hsv.y >= 0.48 && hsv.z >= 0.22) {
            float luma = clamp(hsv.z / 0.74, 0.42, 1.25);
            rgb = clamp(uSashCol * luma, 0.0, 1.0);
        }
    }
    if (uSwapSlash == 1) {
        // HSV Hue-Band 3: Bright Cyan Ki-Slash Trail in player_attack.png (hue 165..205 deg)
        if (hsv.x >= 0.46 && hsv.x <= 0.57 && hsv.y >= 0.28 && hsv.z >= 0.72) {
            float luma = clamp(hsv.z / 0.95, 0.70, 1.15);
            rgb = clamp(uSlashTint * luma, 0.0, 1.0);
        }
    }
    finalColor = vec4(rgb, texel.a) * colDiffuse * fragColor;
}
)";
    m_paletteShader = LoadShaderFromMemory(nullptr, kPaletteSwapFrag);
    if (m_paletteShader.id != 0) {
        m_locSwapArmor = GetShaderLocation(m_paletteShader, "uSwapArmor");
        m_locRobeMid   = GetShaderLocation(m_paletteShader, "uRobeMid");
        m_locRobeHi    = GetShaderLocation(m_paletteShader, "uRobeHi");
        m_locRobeDark  = GetShaderLocation(m_paletteShader, "uRobeDark");
        m_locSashCol   = GetShaderLocation(m_paletteShader, "uSashCol");
        m_locSwapSlash = GetShaderLocation(m_paletteShader, "uSwapSlash");
        m_locSlashTint = GetShaderLocation(m_paletteShader, "uSlashTint");
        m_hasPaletteShader = (m_locSwapArmor >= 0 && m_locRobeMid >= 0);
        if (!m_hasPaletteShader) {
            UnloadShader(m_paletteShader);
            m_paletteShader = Shader{};
        }
    }
}

bool ResourceManager::BeginPlayerPaletteShader(const ItemVisualSpec* armorVisual, const ItemVisualSpec* weaponVisual) const {
    if (!m_hasPaletteShader) return false;
    bool swapArmor = (armorVisual && armorVisual->hasPaletteSwap);
    bool swapSlash = (weaponVisual && weaponVisual->hasSlashTint);
    if (!swapArmor && !swapSlash) return false;

    int iArmor = swapArmor ? 1 : 0;
    int iSlash = swapSlash ? 1 : 0;
    SetShaderValue(m_paletteShader, m_locSwapArmor, &iArmor, SHADER_UNIFORM_INT);
    SetShaderValue(m_paletteShader, m_locSwapSlash, &iSlash, SHADER_UNIFORM_INT);

    if (swapArmor) {
        float mid[3]  = {armorVisual->robeMid.r / 255.0f,  armorVisual->robeMid.g / 255.0f,  armorVisual->robeMid.b / 255.0f};
        float hi[3]   = {armorVisual->robeHi.r / 255.0f,   armorVisual->robeHi.g / 255.0f,   armorVisual->robeHi.b / 255.0f};
        float dark[3] = {armorVisual->robeDark.r / 255.0f, armorVisual->robeDark.g / 255.0f, armorVisual->robeDark.b / 255.0f};
        float sash[3] = {armorVisual->sashColor.r / 255.0f, armorVisual->sashColor.g / 255.0f, armorVisual->sashColor.b / 255.0f};
        SetShaderValue(m_paletteShader, m_locRobeMid, mid, SHADER_UNIFORM_VEC3);
        SetShaderValue(m_paletteShader, m_locRobeHi, hi, SHADER_UNIFORM_VEC3);
        SetShaderValue(m_paletteShader, m_locRobeDark, dark, SHADER_UNIFORM_VEC3);
        SetShaderValue(m_paletteShader, m_locSashCol, sash, SHADER_UNIFORM_VEC3);
    }
    if (swapSlash) {
        float slash[3] = {weaponVisual->slashTint.r / 255.0f, weaponVisual->slashTint.g / 255.0f, weaponVisual->slashTint.b / 255.0f};
        SetShaderValue(m_paletteShader, m_locSlashTint, slash, SHADER_UNIFORM_VEC3);
    }

    BeginShaderMode(m_paletteShader);
    return true;
}

void ResourceManager::EndPlayerPaletteShader() const {
    if (m_hasPaletteShader) {
        EndShaderMode();
    }
}

bool ResourceManager::Init() {
    if (GameManager::Get().IsHeadless()) {
        return true;
    }
    CreateFallbackTexture();
    LoadUIFont();
    LoadEquipmentShaders();
    return LoadArtMapping("data/art_mapping.txt");
}

void ResourceManager::Shutdown() {
    for (auto& kv : m_textures) {
        UnloadTexture(kv.second);
    }
    m_textures.clear();
    m_artPaths.clear();

    if (m_hasPaletteShader) {
        UnloadShader(m_paletteShader);
        m_paletteShader = Shader{};
        m_hasPaletteShader = false;
    }
    if (m_hasFallback) {
        UnloadTexture(m_fallbackTex);
        m_hasFallback = false;
    }
    if (m_customFontLoaded) {
        UnloadFont(m_font);
        m_customFontLoaded = false;
    }
    if (m_dosulFontLoaded) {
        UnloadFont(m_dosulFont);
        m_dosulFontLoaded = false;
    }
}

const Texture2D& ResourceManager::GetTexture(int artId) const {
    auto it = m_textures.find(artId);
    if (it != m_textures.end()) {
        return it->second;
    }
    return m_fallbackTex;
}

bool ResourceManager::HasTexture(int artId) const {
    return m_textures.find(artId) != m_textures.end();
}

void ResourceManager::DrawTextKR(const std::string& text, float x, float y, float fontSize, Color color) const {
    float sx = std::round(x);
    float sy = std::round(y);
    int luminance = static_cast<int>(color.r) + static_cast<int>(color.g) + static_cast<int>(color.b);
    // Only add dark drop shadow behind bright text (e.g. white/gold on meters/buttons);
    // dark ink text on light Hanji parchment stays razor-sharp without muddy shadow.
    if (luminance > 360 && color.a > 20) {
        unsigned char shadowA = static_cast<unsigned char>(std::min(200, static_cast<int>(color.a) * 4 / 5));
        DrawTextEx(m_font, text.c_str(), Vector2{sx + 1.0f, sy + 1.0f}, fontSize, 1.0f, Color{12, 10, 8, shadowA});
    }
    DrawTextEx(m_font, text.c_str(), Vector2{sx, sy}, fontSize, 1.0f, color);
}

float ResourceManager::MeasureTextKR(const std::string& text, float fontSize) const {
    return MeasureTextEx(m_font, text.c_str(), fontSize, 1.0f).x;
}

bool ResourceManager::HasDosulGlyphs(const std::string& utf8Text) const {
    if (utf8Text.empty()) return false;
    const Font& f = GetDosulFont();
    if (f.texture.id == 0 || f.texture.id == GetFontDefault().texture.id) return false;
    const char* ptr = utf8Text.c_str();
    const char* end = ptr + utf8Text.size();
    int count = 0;
    while (ptr < end) {
        int bytes = 0;
        int cp = GetCodepointNext(ptr, &bytes);
        if (bytes <= 0) break;
        if (cp > 32) {
            if (!FontHasRealGlyph(f, cp)) return false;
            ++count;
        }
        ptr += bytes;
    }
    return count > 0;
}

Vector2 ResourceManager::MeasureDosulGlyph(const std::string& text, float fontSize) const {
    const Font& f = GetDosulFont();
    return MeasureTextEx(f, text.c_str(), fontSize, 0.5f);
}

void ResourceManager::DrawDosulGlyphCentered(const std::string& text, Vector2 center, float fontSize,
                                             Color fillColor, Color outlineColor, Color glowColor) const {
    if (text.empty() || fillColor.a == 0) return;
    const Font& f = GetDosulFont();
    Vector2 sz = MeasureTextEx(f, text.c_str(), fontSize, 0.5f);
    Vector2 base{center.x - sz.x * 0.5f, center.y - sz.y * 0.5f};

    // Soft spiritual bloom behind glyph
    if (glowColor.a > 0) {
        float gOff = std::max(1.2f, fontSize * 0.085f);
        static constexpr float kGlowDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto& d : kGlowDirs) {
            DrawTextEx(f, text.c_str(), Vector2{base.x + d[0] * gOff, base.y + d[1] * gOff}, fontSize, 0.5f, glowColor);
        }
    }

    // Crisp 8-direction calligraphy seal outline
    if (outlineColor.a > 0) {
        float oOff = std::max(0.75f, fontSize * 0.048f);
        static constexpr float kOutDirs[8][2] = {
            {1, 0}, {-1, 0}, {0, 1}, {0, -1},
            {0.71f, 0.71f}, {-0.71f, 0.71f}, {0.71f, -0.71f}, {-0.71f, -0.71f}
        };
        for (const auto& d : kOutDirs) {
            DrawTextEx(f, text.c_str(), Vector2{base.x + d[0] * oOff, base.y + d[1] * oOff}, fontSize, 0.5f, outlineColor);
        }
    }

    // Main vibrant seal glyph + subtle bright core
    DrawTextEx(f, text.c_str(), base, fontSize, 0.5f, fillColor);
    Color core{
        static_cast<unsigned char>(std::min(255, static_cast<int>(fillColor.r) + 65)),
        static_cast<unsigned char>(std::min(255, static_cast<int>(fillColor.g) + 65)),
        static_cast<unsigned char>(std::min(255, static_cast<int>(fillColor.b) + 55)),
        static_cast<unsigned char>(static_cast<int>(fillColor.a) * 45 / 100)
    };
    DrawTextEx(f, text.c_str(), Vector2{base.x - 0.35f, base.y - 0.35f}, fontSize, 0.5f, core);
}

std::string ResourceManager::TruncateTextKR(const std::string& text, float maxWidth, float fontSize) const {
    if (text.empty() || maxWidth <= 2.0f) return "";
    if (MeasureTextKR(text, fontSize) <= maxWidth) return text;

    const std::string ellipsis = "...";
    float ellW = MeasureTextKR(ellipsis, fontSize);
    if (ellW >= maxWidth) return "";

    std::string out;
    const char* ptr = text.c_str();
    const char* end = ptr + text.size();
    while (ptr < end) {
        int bytes = 0;
        GetCodepointNext(ptr, &bytes);
        if (bytes <= 0) break;
        std::string candidate = out;
        candidate.append(ptr, static_cast<size_t>(bytes));
        if (MeasureTextKR(candidate, fontSize) + ellW > maxWidth) {
            break;
        }
        out = std::move(candidate);
        ptr += bytes;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + ellipsis;
}

void ResourceManager::DrawTextKRFit(const std::string& text, float x, float y, float maxWidth,
                                    float fontSize, Color color, float minFontSize, int align) const {
    if (text.empty() || maxWidth <= 2.0f) return;

    float useSize = fontSize;
    float measured = MeasureTextKR(text, useSize);
    if (measured > maxWidth && measured > 0.01f) {
        float floorSize = std::min(fontSize, std::max(minFontSize, fontSize * 0.78f));
        float scaled = fontSize * (maxWidth / measured);
        useSize = std::clamp(scaled, floorSize, fontSize);
        measured = MeasureTextKR(text, useSize);
    }

    std::string finalStr = text;
    if (measured > maxWidth) {
        finalStr = TruncateTextKR(text, maxWidth, useSize);
        measured = MeasureTextKR(finalStr, useSize);
    }

    float drawX = x;
    if (align == 1) drawX = x + (maxWidth - measured) * 0.5f;
    else if (align == 2) drawX = x + maxWidth - measured;
    float drawY = y + (fontSize - useSize) * 0.42f;
    DrawTextKR(finalStr, drawX, drawY, useSize, color);
}

std::vector<std::string> ResourceManager::WrapTextKR(const std::string& text, float maxWidth, float fontSize) const {
    std::vector<std::string> lines;
    if (text.empty() || maxWidth <= 4.0f) return lines;

    size_t paraStart = 0;
    while (paraStart <= text.size()) {
        size_t nlPos = text.find('\n', paraStart);
        std::string para = (nlPos == std::string::npos)
            ? text.substr(paraStart)
            : text.substr(paraStart, nlPos - paraStart);
        if (!para.empty() && para.back() == '\r') para.pop_back();

        if (para.empty()) {
            lines.push_back("");
        } else {
            std::string current;
            size_t lastSpaceInCurrent = std::string::npos;
            const char* ptr = para.c_str();
            const char* end = ptr + para.size();

            while (ptr < end) {
                int bytes = 0;
                int cp = GetCodepointNext(ptr, &bytes);
                if (bytes <= 0) break;

                std::string ch(ptr, static_cast<size_t>(bytes));
                std::string candidate = current + ch;
                if (!current.empty() && MeasureTextKR(candidate, fontSize) > maxWidth) {
                    if (lastSpaceInCurrent != std::string::npos && lastSpaceInCurrent > 0) {
                        std::string head = current.substr(0, lastSpaceInCurrent);
                        std::string tail = current.substr(lastSpaceInCurrent + 1);
                        while (!head.empty() && head.back() == ' ') head.pop_back();
                        lines.push_back(head);
                        current = tail + (cp == ' ' ? "" : ch);
                        lastSpaceInCurrent = current.find_last_of(' ');
                    } else {
                        lines.push_back(current);
                        current = (cp == ' ') ? "" : ch;
                        lastSpaceInCurrent = std::string::npos;
                    }
                } else {
                    if (cp == ' ') lastSpaceInCurrent = current.size();
                    current = std::move(candidate);
                }
                ptr += bytes;
            }
            if (!current.empty()) {
                lines.push_back(current);
            }
        }

        if (nlPos == std::string::npos) break;
        paraStart = nlPos + 1;
    }
    return lines;
}

float ResourceManager::DrawTextKRWrapped(const std::string& text, Rectangle bounds, float fontSize,
                                         Color color, float lineSpacing) const {
    if (text.empty() || bounds.width <= 4.0f || bounds.height <= 4.0f) return bounds.y;

    auto lines = WrapTextKR(text, bounds.width, fontSize);
    float lineH = std::max(fontSize + 2.0f, fontSize * lineSpacing);
    int maxLines = std::max(1, static_cast<int>(std::floor((bounds.height + (lineH - fontSize)) / lineH)));

    float y = bounds.y;
    for (int i = 0; i < static_cast<int>(lines.size()) && i < maxLines; ++i) {
        std::string line = lines[static_cast<size_t>(i)];
        if (i == maxLines - 1 && static_cast<int>(lines.size()) > maxLines) {
            line = TruncateTextKR(line + "...", bounds.width, fontSize);
        }
        DrawTextKR(line, bounds.x, y, fontSize, color);
        y += lineH;
    }
    return y;
}
