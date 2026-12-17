#include "world/world_state.hpp"
#include "chat/chat_encoding.hpp"
#include "localization/localization.hpp"
#include "world/compass_radar.hpp"
#include "modules/compass/compass_module.hpp"
#include "modules/world/world_info_module.hpp"
#include "resources/menu_window.hpp"
#include "resources/menu_sprite.hpp"

#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace
{
    auto Check(const bool condition, const char* message) -> void { if (!condition) throw std::runtime_error{message}; }
}

int main(const int argc, char** argv)
{
    try
    {
        using namespace xiui;
        // Year 896 begins at a multiple of 84 days.
        Check(VanaMoon({896, 1, 17}).illumination == 0 && VanaMoon({896, 2, 29}).illumination == 100, "new and full moon");
        Check(!VanaMoon({896, 1, 16}).waxing && VanaMoon({896, 2, 8}).waxing && VanaMoon({896, 2, 8}).illumination == 50, "waning and waxing");
        Check(CompassRadarColor(1, 0, false, false) == 0xFF0040F0 && CompassRadarColor(0x101, 0, false, false) == 0xFF0040F0,
            "ordinary players retain blue radar dots without an enemy-radar job");
        Check(CompassRadarColor(0x100, 0, false, false) == 0xFF30D000 && CompassRadarColor(2, 0, false, false) == 0xFF00B040,
            "native NPC and ally dots do not depend on enemy radar");
        Check(!CompassRadarColor(0, 0, false, true) && !CompassRadarColor(2, 0x31, false, true) &&
            !CompassRadarColor(0x10, 0, false, false) && !CompassRadarColor(1, 0, true, false),
            "inactive, hidden NPC, monster and Monstrosity dots retain native eligibility");
        Check(CompassRadarColor(0x10, 0, false, true) == 0xFF808080 && CompassRadarColor(0x10, 2, false, true) == 0xFF206060,
            "enabled native enemy radar retains living and defeated colors");
        const auto bearing = WideScanBearing({1, 310, -87, 420, 42, 1}, 10, 20);
        Check(bearing && bearing->wide_scan && std::abs(bearing->x - 0.6f) < 0.001f && std::abs(bearing->y - 0.8f) < 0.001f,
            "Wide Scan keeps the horizontal bearing of a tracked target beyond radar range");
        Check(!WideScanBearing({2, 310, 0, 420, 42, 1}, 10, 20) && !WideScanBearing({1, 10, 0, 20, 42, 1}, 10, 20) &&
            !WideScanBearing({1, 310, 0, 420, 0, 1}, 10, 20), "lost, coincident or invalid tracks have no bearing");
        const auto epoch = DecodeVanaTime(0), day = DecodeVanaTime(3456), month = DecodeVanaTime(103680), year = DecodeVanaTime(1244160);
        Check(epoch.year == 886 && epoch.month == 1 && epoch.day == 1 && epoch.weekday == 0, "Vana epoch");
        Check(day.day == 2 && day.weekday == 1 && day.hour == 0 && day.minute == 0, "day rollover");
        Check(month.month == 2 && month.day == 1 && year.year == 887 && year.month == 1, "calendar rollover");
        const auto time = DecodeVanaTime(144 + 72);
        Check(time.hour == 1 && time.minute == 30, "Vana hour and minute rate");
        Check(std::string{HeadingName(-1.570796327f)} == "N" && std::string{HeadingName(0)} == "E" && std::string{HeadingName(1.570796327f)} == "S", "client heading convention");
        Check(WeatherElement(0) == -1 && WeatherElement(6) == 2 && WeatherElement(8) == 1 && WeatherElement(19) == 7, "weather icon mapping");
        {
            const i18n::scope japanese{i18n::language::japanese};
            const auto translated = [](const char* label, const char* original) {
                return std::string_view{label} != original && ToUtf8(FromUtf8(label)) == label;
            };
            for (uint32_t i = 0; i < vana_days.size(); ++i)
                Check(translated(WorldWeekdayLabel(i), vana_days[i]), "every weekday has a UTF-8 Japanese label");
            for (int i = 0; i < static_cast<int>(weather_names.size()); ++i)
                Check(translated(WorldWeatherLabel(i), weather_names[i]), "every weather type has a UTF-8 Japanese label");
            Check(FromUtf8(WorldWeekdayLabel(0)) == L"\u706B\u66DC\u65E5" && FromUtf8(WorldWeatherLabel(0)) == L"\u6674\u308C" &&
                FromUtf8(WorldWeatherLabel(19)) == L"\u95C7" && translated(WorldWeatherLabel(-1), "Weather unavailable"),
                "Firesday, clear skies and darkness use calendar and weather terms");
        }
        Check(std::string_view{WorldWeatherLabel(0)} == "Clear" && std::string_view{WorldWeatherLabel(19)} == "Darkness" &&
            std::string_view{WorldWeatherLabel(20)} == "Weather unavailable", "switching back to English restores the original weather names");
        const auto north = ProjectCompassPoint(0, 140, 3.141592654f, 0.4f);
        const auto east = ProjectCompassPoint(-140, 0, 3.141592654f, 0.4f);
        const auto turned = ProjectCompassPoint(0, 140, 1.570796327f, 0.4f);
        Check(std::abs(north[0]) < 0.001f && north[1] < -25 && east[0] > 55 && std::abs(east[1]) < 0.001f && turned[0] < -55,
            "native compass cardinal placement and camera rotation");
        const auto theme = ui::theme::CreateDefault();
        Check(theme.colors.accent != theme.colors.gold && theme.colors.selected != 0x40F4DA97, "neutral interaction colors");
        settings_store settings{""};
        compass_module compass; compass.ApplyTextDefaults(theme);
        compass.State().bounds = {10, 20, 180, 200}; compass.State().enabled = false;
        *compass.Option(5).slider = 75; *compass.Option(2).toggle = false;
        compass.Save(settings);
        compass_module restored; restored.ApplyTextDefaults(theme); restored.Load(settings);
        Check(!restored.State().enabled && restored.State().bounds.x == 10 && restored.State().bounds.width == 180 && *restored.Option(5).slider == 75 && !*restored.Option(2).toggle, "compass layout and options persist");
        world_info_module info; info.ApplyTextDefaults(theme); info.State().bounds = {30, 40, 260, 90};
        *info.Option(4).toggle = true; *info.Option(5).choice = 2;
        *info.Option(9 + 10).toggle = true;
        info.Save(settings);
        world_info_module restoredInfo; restoredInfo.ApplyTextDefaults(theme); restoredInfo.Load(settings);
        Check(restoredInfo.State().bounds.x == 30 && *restoredInfo.Option(4).toggle && *restoredInfo.Option(5).choice == 2 && *restoredInfo.Option(9 + 10).toggle, "world text profiles and options persist");
        ui::design_system design;
        module_render_context context{design, nullptr, true};
        hud_snapshot snapshot{};
        restoredInfo.Render(snapshot, context);
        Check(restoredInfo.State().bounds.height > 45 && restoredInfo.State().bounds.height < 51 && !settings.ReadBool("world", "background", true), "compact frameless date row");
        *restoredInfo.Option(4).toggle = false; restoredInfo.Render(snapshot, context);
        Check(restoredInfo.State().bounds.height < 35, "compact time and weather rows");
        const float stackedHeight = restoredInfo.State().bounds.height;
        *restoredInfo.Option(6).choice = 1; restoredInfo.OnOptionChanged(6);
        restoredInfo.Render(snapshot, context);
        Check(restoredInfo.State().bounds.height < stackedHeight && restoredInfo.State().bounds.width == 260 && restoredInfo.State().bounds.x == 30,
            "one row retains the configured width and anchor while removing the weather line break");
        *restoredInfo.Option(4).toggle = true;
        restoredInfo.Render(snapshot, context);
        Check(restoredInfo.State().bounds.height < stackedHeight, "the optional date joins the same single row");
        *restoredInfo.Option(6).choice = 2; restoredInfo.OnOptionChanged(6);
        std::array<world_info_part_module, 4> parts{{{restoredInfo, 0}, {restoredInfo, 1}, {restoredInfo, 2}, {restoredInfo, 3}}};
        for (auto& part : parts) Check(part.PreviewVisible() && part.PositionBoundsReady(), "independent elements receive their own editable anchors");
        Check(!restoredInfo.HasEditableBounds() && !restoredInfo.PreviewVisible(), "independent elements replace the grouped edit handle");
        parts[2].State().bounds.x = 460; parts[2].State().bounds.y = 180;
        parts[0].State().bounds.x = 1000; parts[0].State().bounds.y = 700;
        Check(parts[2].State().bounds.x == 460 && parts[2].State().bounds.y == 180 && restoredInfo.State().bounds.x == 30,
            "moving the clock leaves weather and the grouped anchor in place");
        *restoredInfo.Option(3).toggle = false;
        Check(!parts[2].PreviewVisible() && parts[0].PreviewVisible(), "hidden weather removes only its own movement target");
        restoredInfo.State().enabled = false;
        for (auto& part : parts) Check(!part.PreviewVisible(), "the World Info master hides every independent preview");
        restoredInfo.State().enabled = true; *restoredInfo.Option(3).toggle = true;
        restoredInfo.Save(settings);
        world_info_module independent; independent.ApplyTextDefaults(theme); independent.Load(settings);
        world_info_part_module savedWeather{independent, 2}, savedTime{independent, 0};
        Check(independent.Independent() && savedWeather.State().bounds.x == 460 && savedTime.State().bounds.y == 700,
            "independent arrangement and separate positions survive settings/profile reloads");
        *independent.Option(6).choice = 1; independent.OnOptionChanged(6);
        Check(independent.HasEditableBounds() && !savedWeather.HasEditableBounds() && savedWeather.State().bounds.x == 460,
            "returning to a grouped layout retains the independent positions");
        restored.State().enabled = true; restored.Render(snapshot, context);
        Check(restored.State().bounds.height < 180 * 0.6f, "native compass is flattened rather than circular");
        settings_store legacy{""};
        legacy.WriteRect("layout.world", {42, 56, 236, 74}); legacy.WriteBool("world", "background", true);
        legacy.WriteFloat("text.world.time", "scale", 0.95f); legacy.WriteFloat("text.world.weather", "scale", 1.1f);
        world_info_module compact; compact.ApplyTextDefaults(theme); compact.Load(legacy); compact.Save(legacy);
        Check(compact.State().bounds.x == 42 && compact.State().bounds.y == 56 && compact.State().bounds.width == 160 &&
            std::abs(legacy.ReadFloat("text.world.time", "scale", 0) - 0.85f) < 0.001f &&
            std::abs(legacy.ReadFloat("text.world.weather", "scale", 0) - 1.1f) < 0.001f, "compact migration preserves positions and custom text sizes");
        legacy.WriteRect("layout.compass", {44, 66, 144, 164}); legacy.WriteBool("compass", "heading", true);
        compass_module nativeCompass; nativeCompass.ApplyTextDefaults(theme); nativeCompass.Load(legacy); nativeCompass.Save(legacy);
        Check(nativeCompass.State().bounds.x == 44 && nativeCompass.State().bounds.y == 66 && nativeCompass.State().bounds.width == 128 &&
            !*nativeCompass.Option(3).toggle, "old compass defaults migrate to native proportions");
        if (argc > 1)
        {
            std::ifstream file{argv[1], std::ios::binary | std::ios::ate}; Check(static_cast<bool>(file), "open native window DAT");
            std::vector<uint8_t> bytes(static_cast<size_t>(file.tellg())); file.seekg(0); file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
            const auto decoded = resources::DecodeMenuWindow(bytes);
            Check(decoded && decoded->textures[0].width > 0 && decoded->patches[0].width > 0, "shared texture decoder retains native windows");
        }
        if (argc > 2)
        {
            std::ifstream file{argv[2], std::ios::binary | std::ios::ate}; Check(static_cast<bool>(file), "open native UI DAT");
            std::vector<uint8_t> bytes(static_cast<size_t>(file.tellg())); file.seekg(0); file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
            std::optional<resources::menu_sprite> compassDefinition;
            for (size_t at = 0; at + 16 <= bytes.size();)
            {
                uint32_t meta{}; std::memcpy(&meta, bytes.data() + at + 4, 4);
                const size_t size = ((meta >> 7) & 0xFFFFF) * size_t{16};
                Check(size >= 16 && size <= bytes.size() - at, "native section bounds");
                if ((meta & 0x7F) == 0x31 && size >= 35 && std::string_view{reinterpret_cast<const char*>(bytes.data() + at + 16), 16} == "menu    compass ")
                {
                    const auto payload = std::span{bytes}.subspan(at + 16, size - 16);
                    compassDefinition = resources::DecodeMenuSprite(payload);
                    Check(!resources::DecodeMenuSprite(payload.first(80)), "truncated compass definition rejected");
                    break;
                }
                at += size;
            }
            Check(compassDefinition && compassDefinition->size() == 6 && (*compassDefinition)[0].size() == 4, "native compass has four rim quadrants and five glyph groups");
            const auto& rim = (*compassDefinition)[0];
            Check(rim[0].points[0] == -128 && rim[0].points[1] == -128 && rim[3].points[6] == 128 && rim[3].points[7] == 128 &&
                rim[0].uv_flags == 0 && rim[1].uv_flags == 1 && rim[2].uv_flags == 2 && rim[3].uv_flags == 3, "DAT rim geometry and UV mirrors retained");
            const auto& northGlyph = (*compassDefinition)[4][0]; const auto& marker = (*compassDefinition)[5][0];
            Check(northGlyph.texture == "news    " && northGlyph.width == 16 && northGlyph.colors[0] == 0x7F7F4040 &&
                marker.texture == "marker  " && marker.width == 6 && marker.u == 48 && marker.v == 21 && marker.additive, "native direction tint and additive marker retained");
        }
        std::puts("world smoke passed"); return 0;
    }
    catch (const std::exception& error) { std::fprintf(stderr, "world smoke failed: %s\n", error.what()); return 1; }
}
