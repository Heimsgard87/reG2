// port/net engine (port/docs/netcode.md, "Playing"): what a client shows over the frame: the connection's status (the ping,
// an outage), the round's panel (warmup, countdown, results, votes) and announcements.
#include "internal.hpp"
#include "dev/dev.hpp"
#include "Source/Camera.hpp"
#include "Source/Draw.hpp"
#include "Source/Frontend.hpp"
#include "Source/Game.hpp"
#include "Source/Player.hpp"
#include "Source/enums.hpp"
#include "Source/gtx_0x106C.hpp"
#include <algorithm>
#include <ctype.h>
#include <chrono>
#include <string>
#include <vector>
#if defined(GTA2_PORT_SDL)
#include "port/src/minimap_internal.hpp"
#endif
#include "Source/Hud.hpp"
#include "Source/hud_brief_priority.hpp"
#include <optional>

namespace
{
// The corner holds the round's line, GTA2_NET_STATS's and the ping's
wchar_t gStatusCorner[256], gStatusCentre[64];
wchar_t gBanner[64];
int gWarning; // SetNetWarning's level
} // namespace

namespace
{
void Widen(const std::string& text, wchar_t* out, size_t size)
{
    size_t n = 0;
    for (; n < text.size() && n + 1 < size; n++)
    {
        out[n] = (wchar_t)(unsigned char)text[n];
    }
    out[n] = 0;
}
} // namespace

namespace
{
wchar_t gAnnouncement[128];
long long gAnnouncementUntilMs;
std::optional<Hud_Brief> gGangMissionBrief;
long long gGangBriefNextTickMs = 0;
int gGangBriefGeneration = -1;
std::vector<std::vector<wchar_t>> gPanel; // SetNetPanel's lines, widened
struct FactionMenuLine
{
    std::vector<wchar_t> label;
    std::vector<wchar_t> count;
    int icon;
};

std::vector<FactionMenuLine> gFactionChoices;
int gFactionCursor = -1;
bool gFactionMenuIsPhone = false;
bool gFactionMenuIsContracts = false;
bool gShowGangBalanceHint = false;
int gGangPowerLevel = -1;
int gGangPowerIcon = -1;
bool gGangScoresVisible = false;

uint32_t gGangScores[3] = {};

int gGangScoreIcons[3] = {-1, -1, -1};
struct ChatLine
{
    std::vector<wchar_t> text;
    long long untilMs;
};
std::vector<ChatLine> gChatLines; // AddChatLine's, the oldest first
long long NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

// Over the frame for 4 s, as the netcode's other lines: the game's own message line is in the HUD, which the rollback
// restores to before the message (it showed for a frame)
void net::engine::ShowHudMessage(const char* text)
{
    Widen(text, gAnnouncement, sizeof(gAnnouncement) / sizeof(gAnnouncement[0]));
    gAnnouncementUntilMs = NowMs() + 4000;
}

void net::engine::ShowGangMissionBrief(const std::string& id)
{
    if (gHud_2B00 && GangWarfareEnabled() &&
    (id == "gwintz" || id == "gwinty" ||
     id == "gwintl" || id == "gwintn" ||
     id == "gwretz" || id == "gwrety" || id == "gwretl" || id == "gwretn" ||
     id == "gwdelz" || id == "gwdely" || id == "gwdell" ||
     id == "gwcmpz" || id == "gwcmpy" ||
     id == "gwcmpl" || id == "gwcmpn" ||
     id == "gwpatz" || id == "gwpaty" ||
     id == "gwpatl" ||
     id == "gwvanz" || id == "gwvany" ||
     id == "gwvanl"))
{
    gGangMissionBrief.emplace();

        gGangMissionBrief->SetHudBrief(
            hud_brief_priority::now_3, id.c_str());

        gGangBriefNextTickMs = NowMs() + 33;
        gGangBriefGeneration = GameGeneration();
    }
}

void net::engine::AddChatLine(const std::string& line)
{
    const size_t kKept = 5;
    if (gChatLines.size() == kKept)
    {
        gChatLines.erase(gChatLines.begin());
    }
    ChatLine chat{std::vector<wchar_t>(line.size() + 1, 0), NowMs() + 10000};
    Widen(line, chat.text.data(), chat.text.size());
    gChatLines.push_back(chat);
}

void net::engine::SetNetPanel(const std::vector<std::string>& lines)
{
    gPanel.resize(lines.size());
    for (size_t i = 0; i < lines.size(); i++)
    {
        gPanel[i].assign(lines[i].size() + 1, 0);
        Widen(lines[i], gPanel[i].data(), gPanel[i].size());
    }
}
void net::engine::SetGangPowerHud(int power, int icon)
{
    gGangPowerLevel = power;
    gGangPowerIcon = icon;
}
void net::engine::SetGangScoreHud(
    bool visible,
    const uint32_t scores[3],
    const int icons[3])
{
    gGangScoresVisible = visible;

    if (!visible)
    {
        return;
    }

    for (int i = 0; i < 3; i++)
    {
        gGangScores[i] = scores[i];
        gGangScoreIcons[i] = icons[i];
    }
}
void net::engine::SetFactionMenu(
    const std::vector<FactionMenuRow>& choices,
    int cursor,
    bool phoneMenu,
    bool contractsMenu,
    bool showBalanceHint)
{
    gFactionMenuIsPhone = phoneMenu;
    gFactionMenuIsContracts = contractsMenu;
    gShowGangBalanceHint = showBalanceHint && !phoneMenu && !contractsMenu;
    gFactionCursor = cursor;
    gFactionChoices.resize(choices.size());

    for (size_t i = 0; i < choices.size(); i++)
    {
        FactionMenuLine& row = gFactionChoices[i];

        std::string label = choices[i].name;

        for (char& c : label)
        {
            c = (char)toupper((unsigned char)c);
        }

        row.label.assign(label.size() + 1, 0);
        Widen(label, row.label.data(), row.label.size());

        const std::string count =
        phoneMenu
            ? choices[i].detail
            : std::to_string(choices[i].players) +
              (choices[i].players == 1
                  ? " PLAYER" : " PLAYERS");

        row.count.assign(count.size() + 1, 0);
        Widen(count, row.count.data(), row.count.size());

        row.icon = choices[i].icon;
    }
}

void net::engine::SetNetBanner(const std::string& text)
{
    // The message font has capitals only
    std::string upper(text);
    for (char& c : upper)
    {
        c = (char)toupper((unsigned char)c);
    }
    Widen(upper, gBanner, sizeof(gBanner) / sizeof(gBanner[0]));
}

void net::engine::SetNetStatus(const std::string& corner, const std::string& centre)
{
    Widen(corner, gStatusCorner, sizeof(gStatusCorner) / sizeof(gStatusCorner[0]));
    Widen(centre, gStatusCentre, sizeof(gStatusCentre) / sizeof(gStatusCentre[0]));
}

void net::engine::SetNetWarning(int level)
{
    gWarning = level;
}

namespace
{
// The bad connection icon on the line at <y>, right-aligned to <right>: the game's lightning bolt (a power-up's) and a
// word in the text font, "LAG" yellow, "NO SIGNAL" red and blinking
void DrawWarning(s32 right, s32 y)
{
    const long long blink = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() % 800;
    if (!gWarning || (gWarning >= 2 && blink >= 500))
    {
        return;
    }
    const s16 kBolt = 150; // a user sprite, 20x30
    const s32 kBoltWidth = 15; // drawn at 3/4
    const s32 kFontYellow = 7, kFontRed = 5; // font remaps
    const Fix16 x = Fix16(right - kBoltWidth / 2), top = Fix16(y + 12);
    const s32 sprites = palette_types_enum::sprites_2, remaps = palette_types_enum::font_remaps_8;
    DrawFigure(sprite_types_enum::user_6, kBolt, UI_X(x), UI_Y(top), Ang16(0), gViewCamera->mUiScale * 3 / 4, sprites, 0, 0, 0, false);
    wchar_t text[16];
    Widen(gWarning >= 2 ? "NO SIGNAL" : "LAG", text, sizeof(text) / sizeof(text[0]));
    const s32 textRight = right - kBoltWidth - 4;
    DrawStringScaledPalette(text, textRight - Frontend::GetMaxTextWidth(text, gStyleTextFont), y, gStyleTextFont, remaps,
                            gWarning >= 2 ? kFontRed : kFontYellow, 0, 0);
}

// <text> centred at <y>, wrapped at spaces to fit <w> less a margin; the y under it. No std::wstring, whose
// traits assume a 4-byte wchar_t (the port has -fshort-wchar)
s32 DrawCentredWrapped(const wchar_t* text, s32 w, s32 y, s32 lineHeight)
{
    std::vector<wchar_t> line(1, 0); // 0-terminated
    size_t lineEnd = 0; // the last fitting word's end
    for (const wchar_t* c = text;; c++)
    {
        if (*c == ' ' || !*c)
        {
            if (Frontend::GetMaxTextWidth(line.data(), gStyleTextFont) > w - 32 && lineEnd)
            {
                // over: draw up to the last word that fitted, start again after it
                std::vector<wchar_t> rest(line.begin() + lineEnd + 1, line.end());
                line.resize(lineEnd);
                line.push_back(0);
                DrawStringScaled(line.data(), (w - Frontend::GetMaxTextWidth(line.data(), gStyleTextFont)) / 2, y, gStyleTextFont);
                y += lineHeight;
                line = rest;
            }
            lineEnd = line.size() - 1;
            if (!*c)
            {
                break;
            }
        }
        line.insert(line.end() - 1, *c);
    }
    if (line[0])
    {
        DrawStringScaled(line.data(), (w - Frontend::GetMaxTextWidth(line.data(), gStyleTextFont)) / 2, y, gStyleTextFont);
        y += lineHeight;
    }
    return y;
}
void DrawGangPowerHud()
{
#if defined(GTA2_PORT_SDL)
    if (!net::engine::GangWarfareEnabled() ||
        gGangPowerLevel < 0 ||
        gGangPowerLevel > 3 ||
        gGangPowerIcon < 0)
    {
        return;
    }

    // Position in the HUD's 640x480 layout.
    constexpr s32 iconX = 18;
    constexpr s32 iconY = 42;

    constexpr s32 meterX = 34;
    constexpr s32 meterY = 37;

    constexpr s32 segmentWidth = 11;
    constexpr s32 segmentHeight = 9;
    constexpr s32 segmentGap = 3;

    // Draw the faction emblem.
    DrawFigureScaled(
        sprite_types_enum::user_6,
        gGangPowerIcon,
        iconX, iconY,
        Ang16(0),
        palette_types_enum::sprites_2,
        0, 0, 0);

    // Traffic-light colours.
    const u32 green =
        PortMinimap::Rgba(0.25f, 0.90f, 0.32f, 1.0f);

    const u32 amber =
        PortMinimap::Rgba(1.0f, 0.72f, 0.12f, 1.0f);

    const u32 red =
        PortMinimap::Rgba(0.95f, 0.18f, 0.12f, 1.0f);

    const u32 inactive =
        PortMinimap::Rgba(0.12f, 0.14f, 0.13f, 0.9f);

    const u32 border =
        PortMinimap::Rgba(0.44f, 0.46f, 0.42f, 0.9f);

    const u32 active =
        gGangPowerLevel == 3 ? green :
        gGangPowerLevel == 2 ? amber : red;

    // Convert HUD layout coordinates into screen pixels.
    auto rect = [](s32 left, s32 top,
                   s32 right, s32 bottom, u32 colour)
    {
        PortMinimap::DrawRect(
            UI_X(Fix16(left)).ToFloat(),
            UI_Y(Fix16(top)).ToFloat(),
            UI_X(Fix16(right)).ToFloat(),
            UI_Y(Fix16(bottom)).ToFloat(),
            colour);
    };

    for (int i = 0; i < 3; ++i)
    {
        const s32 x =
            meterX + i * (segmentWidth + segmentGap);

        // Outer housing.
        rect(
            x, meterY,
            x + segmentWidth,
            meterY + segmentHeight,
            gGangPowerLevel == 0 ? red : border);

        // Illuminated or extinguished segment.
        rect(
            x + 1, meterY + 1,
            x + segmentWidth - 1,
            meterY + segmentHeight - 1,
            i < gGangPowerLevel ? active : inactive);
    }
#endif
}
void DrawGangScoreHud()
{
#if defined(GTA2_PORT_SDL)

    if (!gGangScoresVisible ||
        !net::engine::GangWarfareEnabled())
    {
        return;
    }

    // Compact faction scores below the gang meter. Keep the centre free for frag notices.
    if (!gViewCamera)
    {
        return;
    }
    const Fix16 scale = gViewCamera->mUiScale * Fix16(12288, 0); // 75% of normal HUD scale
    const Fix16 centreY = PortUiY(Fix16(64));
    Fix16 left = PortUiX(Fix16(8));
    for (int i = 0; i < 3; i++)
    {
        if (gGangScoreIcons[i] < 0)
        {
            continue;
        }

        DrawFigure(sprite_types_enum::user_6, gGangScoreIcons[i],
                   left + Fix16(10) * scale, centreY, Ang16(0), scale,
                   palette_types_enum::sprites_2, 0, 0, 0, false);

        wchar_t scoreText[16];
        Widen(std::to_string(gGangScores[i]), scoreText, sizeof(scoreText) / sizeof(scoreText[0]));
        const Fix16 textX = left + Fix16(23) * scale;
        DrawString(scoreText, textX, centreY - Fix16(12) * scale, gStyleTextFont, scale,
                   palette_types_enum::sprites_2, 0, 0, 0);
        const s32 width = Frontend::GetMaxTextWidth(scoreText, gStyleTextFont);
        left = textX + Fix16((width < 24 ? 24 : width) + 7) * scale;
    }

#endif
}
s32 DrawFactionMenu(s32 w, s32 y, s32 lineHeight)
{
    const auto drawIcon = [](int icon, s32 x, s32 centreY) {
        DrawFigureScaled(sprite_types_enum::user_6, icon, x, centreY, Ang16(0),
                         palette_types_enum::sprites_2, 0, 0, 0);
    };
    const auto drawCell = [](wchar_t* text, s32 x, s32 top, bool selected) {
        if (selected)
        {
            DrawStringScaledPalette(text, x, top, gStyleTextFont, palette_types_enum::font_remaps_8, 7, 0, 0);
        }
        else
        {
            DrawStringScaled(text, x, top, gStyleTextFont);
        }
    };

    // Centre the emblem and title as one unit. Faction selection keeps its individual row emblems.
    if (gFactionMenuIsPhone)
    {
        wchar_t services[] = L"GANG SERVICES";
        wchar_t contracts[] = L"CONTRACTS";
        wchar_t* title = gFactionMenuIsContracts ? contracts : services;
        const s32 badge = gGangPowerIcon >= 0 ? 32 : 0;
        const s32 left = (w - Frontend::GetMaxTextWidth(title, gStyleTextFont) - badge) / 2;
        if (badge)
        {
            drawIcon(gGangPowerIcon, left + 11, y + lineHeight / 2);
        }
        DrawStringScaled(title, left + badge, y, gStyleTextFont);
        y += lineHeight;
    }
    else
    {
        y = DrawCentredWrapped(L"SELECT YOUR FACTION", w, y, lineHeight);
    }
    y += 10;

    const s32 gutter = gFactionMenuIsPhone ? 0 : 36;
    s32 menuWidth = 300;
    for (FactionMenuLine& row : gFactionChoices)
    {
        const s32 labelWidth = Frontend::GetMaxTextWidth(row.label.data(), gStyleTextFont);
        const s32 detailWidth = Frontend::GetMaxTextWidth(row.count.data(), gStyleTextFont);
        const s32 requiredWidth = gutter + labelWidth + 24 + detailWidth;
        if (requiredWidth > menuWidth)
        {
            menuWidth = requiredWidth;
        }
    }

    const s32 left = (w - menuWidth) / 2;
    const s32 right = left + menuWidth;
    for (size_t i = 0; i < gFactionChoices.size(); ++i)
    {
        FactionMenuLine& row = gFactionChoices[i];
        if (!gFactionMenuIsPhone && row.icon >= 0)
        {
            drawIcon(row.icon, left + 12, y + lineHeight / 2);
        }

        const bool selected = (int)i == gFactionCursor;
        drawCell(row.label.data(), left + gutter, y, selected);
        if (row.count[0])
        {
            const s32 detailX = right - Frontend::GetMaxTextWidth(row.count.data(), gStyleTextFont);
            drawCell(row.count.data(), detailX, y, selected);
        }
        y += lineHeight + 10;
    }

    y += 4;
    if (gShowGangBalanceHint)
    {
        y = DrawCentredWrapped(L"BOTS BALANCE THE TEAMS", w, y, lineHeight) + 6;
    }
    const wchar_t* controls = gFactionMenuIsPhone ? L"UP / DOWN   ENTER SELECT   ESC CLOSE"
                                                 : L"UP / DOWN   ENTER TO JOIN";
    return DrawCentredWrapped(controls, w, y, lineHeight);
}

bool IsTableRow(const std::vector<wchar_t>& line)
{
    return std::find(line.begin(), line.end(), (wchar_t)'\t') != line.end();
}

// A row's cells, split at its tabs (each 0-terminated)
std::vector<std::vector<wchar_t>> Cells(const std::vector<wchar_t>& line)
{
    std::vector<std::vector<wchar_t>> cells(1);
    for (wchar_t c : line)
    {
        if (c == (wchar_t)'\t' || !c)
        {
            cells.back().push_back(0);
            if (!c)
            {
                break;
            }
            cells.emplace_back();
        }
        else
        {
            cells.back().push_back(c);
        }
    }
    return cells;
}

bool Numeric(const std::vector<wchar_t>& cell)
{
    return cell[0] == (wchar_t)'-' ? !cell[1] : cell[0] >= (wchar_t)'0' && cell[0] <= (wchar_t)'9';
}

// gPanel's rows [first, end) as a table centred in <w>: the columns as wide as their widest cell, a column of numbers
// ("-": none) under its heading right-aligned, the others left-aligned (the font is proportional: spaces can't line them
// up); the y under it
s32 DrawTable(size_t first, size_t end, s32 w, s32 y, s32 lineHeight)
{
    const s32 kGap = 24;
    std::vector<std::vector<std::vector<wchar_t>>> rows;
    std::vector<s32> widths;
    for (size_t i = first; i < end; i++)
    {
        rows.push_back(Cells(gPanel[i]));
        for (size_t c = 0; c < rows.back().size(); c++)
        {
            const s32 cw = Frontend::GetMaxTextWidth(rows.back()[c].data(), gStyleTextFont);
            if (c >= widths.size())
            {
                widths.push_back(0);
            }
            widths[c] = cw > widths[c] ? cw : widths[c];
        }
    }
    std::vector<bool> right(widths.size(), true); // every cell under the first row numeric (or empty)
    for (size_t r = 1; r < rows.size(); r++)
    {
        for (size_t c = 0; c < rows[r].size(); c++)
        {
            right[c] = right[c] && (!rows[r][c][0] || Numeric(rows[r][c]));
        }
    }
    s32 total = 0;
    for (size_t c = 0; c < widths.size(); c++)
    {
        total += widths[c] + (c && widths[c] ? kGap : 0);
    }
    for (auto& row : rows)
    {
        s32 x = (w - total) / 2;
        for (size_t c = 0; c < row.size(); c++)
        {
            const s32 cw = Frontend::GetMaxTextWidth(row[c].data(), gStyleTextFont);
            DrawStringScaled(row[c].data(), right[c] ? x + widths[c] - cw : x, y, gStyleTextFont);
            x += widths[c] + (widths[c] ? kGap : 0);
        }
        y += lineHeight;
    }
    return y;
}
} // namespace

void net::engine::DrawOverlay()
{
    Camera* cam = gViewCamera;
    if (!cam)
    {
        return;
    }
    // In the HUD's 640x480 layout: DrawStringScaled scales it and keeps a text near an edge at the screen's edge
    const s32 w = 640, h = 480;
    // The corner's lines, right-aligned, the last one at the bottom
    s32 cornerY = h - 24;
    wchar_t* cornerEnd = gStatusCorner;
    while (*cornerEnd)
    {
        cornerEnd++;
    }
    for (wchar_t* end = cornerEnd; end > gStatusCorner; cornerY -= 16)
    {
        wchar_t* start = end;
        while (start > gStatusCorner && start[-1] != '\n')
        {
            start--;
        }
        std::vector<wchar_t> line(start, end);
        line.push_back(0);
        DrawStringScaled(line.data(), w - 8 - Frontend::GetMaxTextWidth(line.data(), gStyleTextFont), cornerY, gStyleTextFont);
        end = start > gStatusCorner ? start - 1 : start;
    }
    DrawWarning(w - 8, cornerY - 4);
    // The chat lines sent, left-aligned above the lines being typed (the game's, at the bottom: Hud_ChatInput)
    const long long nowMs = NowMs();
    gChatLines.erase(std::remove_if(gChatLines.begin(), gChatLines.end(), [nowMs](const ChatLine& c) { return c.untilMs <= nowMs; }),
                     gChatLines.end());
    const s32 chatLine = GetLineSpacingFromFontType(gStyleTextFont);
    s32 chatY = h - chatLine;
    for (Player* p = gGame_0x40 ? gGame_0x40->IterateFirstPlayer() : NULL; p; p = gGame_0x40->IterateNextPlayer())
    {
        chatY -= p->mIsChatting ? chatLine : 0;
    }
    for (size_t i = gChatLines.size(); i-- > 0; chatY -= chatLine)
    {
        DrawStringScaled(gChatLines[i].text.data(), 8, chatY, gStyleTextFont);
    }
    // The scoreboard instead of the panel, the announcement and the banner, which it would cover
    const bool board = DrawScoreboard();
    // The panel near the top (the HUD's score and wanted level are above it), the announcement under it
    const s32 kLine = 16;
    s32 panelY = 56;

    const bool factionMenu =
        gFactionCursor >= 0 &&
        !gFactionChoices.empty() &&
        !board &&
        !MenuOpen();

    if (factionMenu)
    {
        panelY = DrawFactionMenu(w, panelY, kLine);
    }
        if (!board && !factionMenu && !MenuOpen())
    {
        DrawGangPowerHud();
        DrawGangScoreHud();
    }

    for (size_t i = 0;
        i < gPanel.size() && !board && !factionMenu;)
    {
        if (IsTableRow(gPanel[i]))
        {
            size_t end = i;
            while (end < gPanel.size() && IsTableRow(gPanel[end]))
            {
                end++;
            }
            panelY = DrawTable(i, end, w, panelY, kLine);
            i = end;
            continue;
        }
        panelY = gPanel[i][0] ? DrawCentredWrapped(gPanel[i].data(), w, panelY, kLine) : panelY + kLine;
        i++;
    }
    if (gGangMissionBrief)
{
    if (!GangWarfareEnabled() ||
        gGangBriefGeneration != GameGeneration())
    {
        gGangMissionBrief.reset();
    }
    else
    {
        const long long now = NowMs();

        while (gGangMissionBrief->mCurrBriefs &&
               now >= gGangBriefNextTickMs)
        {
            gGangMissionBrief->UpdateBrief();
            gGangBriefNextTickMs += 33;
        }

        if (!gGangMissionBrief->mCurrBriefs)
        {
            gGangMissionBrief.reset();
        }
        else if (!MenuOpen() && !board)
        {
            gGangMissionBrief->DrawBrief();
        }
    }
}
    if (gAnnouncement[0] && NowMs() < gAnnouncementUntilMs && !MenuOpen() && !board) // the pause menu would hide it
    {
        const s32 ay =
    gPanel.empty() && !factionMenu
        ? h / 4
        : (panelY + 8 > h / 4 ? panelY + 8 : h / 4);
        DrawCentredWrapped(gAnnouncement, w, ay, kLine);
    }
    if (gBanner[0] && !board && !factionMenu)
    {
        const s32 bw = Frontend::GetMaxTextWidth(gBanner, gStyleMessageFont);
        DrawStringScaled(gBanner, (w - bw) / 2, h / 2 - 24, gStyleMessageFont);
    }
    if (gStatusCentre[0])
    {
        DrawStringScaled(gStatusCentre, (w - Frontend::GetMaxTextWidth(gStatusCentre, gStyleTextFont)) / 2, h / 3, gStyleTextFont);
    }
    DebugDrawMarker(cam); // GTA2_NET_MARKER (dev/checks.cpp)
}
