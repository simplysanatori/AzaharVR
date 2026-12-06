// Copyright 2026 AzaharVR contributors
// Licensed under GPLv3 (version 3)
// Refer to the license.txt file included.
//
// Based on PokeDaisy by Lidor Itzhari - https://github.com/lidor30/pokedaisy

#include "frame_xr/menu/pokedaisy_companion.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace FrameXr::Menu {

namespace PD = Input::PokeDaisy3ds;

namespace {

uint32_t HpColor(uint16_t hp, uint16_t max_hp) {
    if (max_hp == 0) {
        return 0x55AA55u;
    }
    const float r = static_cast<float>(hp) / static_cast<float>(max_hp);
    if (r > 0.5f) {
        return 0x4EC978u;
    }
    if (r > 0.2f) {
        return 0xF0B429u;
    }
    return 0xE5534Bu;
}

std::string EffLabel(int pct) {
    switch (pct) {
    case 0:
        return "0x";
    case 25:
        return "0.25x";
    case 50:
        return "0.5x";
    case 200:
        return "2x";
    case 400:
        return "4x";
    default:
        return "1x";
    }
}

uint32_t EffColor(int pct) {
    if (pct >= 200) {
        return 0x3FA129u;
    }
    if (pct == 0) {
        return 0x5E6470u;
    }
    if (pct < 100) {
        return 0xC84B4Bu;
    }
    return 0x3B4858u;
}

std::string MonTitle(const PD::CartDatabase& db, const PD::PartyMon& mon) {
    if (mon.is_egg) {
        return "Egg";
    }
    if (!mon.nickname_ascii.empty()) {
        return mon.nickname_ascii;
    }
    const auto sp = db.SpeciesName(mon.species);
    if (!sp.empty()) {
        return std::string(sp);
    }
    return "#" + std::to_string(mon.species);
}

std::string SpeciesOrNum(const PD::CartDatabase& db, uint16_t species) {
    const auto sp = db.SpeciesName(species);
    if (!sp.empty()) {
        return std::string(sp);
    }
    return "#" + std::to_string(species);
}

std::string MoveOrNum(const PD::CartDatabase& db, uint16_t move_id) {
    const auto nm = db.MoveName(move_id);
    if (!nm.empty()) {
        return std::string(nm);
    }
    return "Move #" + std::to_string(move_id);
}

std::string ItemOrNum(const PD::CartDatabase& db, uint16_t item_id) {
    const auto nm = db.ItemName(item_id);
    if (!nm.empty()) {
        return std::string(nm);
    }
    return "Item #" + std::to_string(item_id);
}

} // namespace

PokeDaisyCompanion::PokeDaisyCompanion() : kit_(1.0f) {
    canvas_.Init(kWidth, kHeight);
}

uint32_t PokeDaisyCompanion::GameAccentRgb(uint64_t title_id) {
    switch (title_id) {
    case PD::kTitlePokemonX:
    case PD::kTitlePokemonXLegacy:
        return 0x4A90E2u;
    case PD::kTitlePokemonY:
    case PD::kTitlePokemonYLegacy:
        return 0xD94A4Au;
    case PD::kTitleOmegaRuby:
        return 0xD94040u;
    case PD::kTitleAlphaSapphire:
        return 0x3E7FD6u;
    case PD::kTitlePokemonSun:
        return 0xF28C28u;
    case PD::kTitlePokemonMoon:
        return 0x6E64D9u;
    default:
        return Tok::kPrimary;
    }
}

void PokeDaisyCompanion::DrawTypePill(float x, float cy, uint8_t type_id) {
    if (type_id >= PD::kTypeCount) {
        return;
    }
    const std::string label(PD::kTypeNames[type_id]);
    const float w = kit_.TextWidthSized(11.0f, true, label) + 12.0f;
    const Rect r{x, cy - 9.0f, x + w, cy + 9.0f};
    kit_.Fill(r, 6.0f, PD::kTypeColorsRgb[type_id], 0.92f);
    kit_.TextSized(r.Cx(), cy + 3.5f, 11.0f, true, 0xFFFFFFu, label, 1);
}

void PokeDaisyCompanion::Draw(uint64_t title_id, const PD::CartDatabase& db,
                              const PD::CompanionSample& sample, const PD::BattleSnapshot& battle,
                              const CompanionViewState& state) {
    hits_.clear();
    last_max_scroll_ = 0;
    kit_.Begin(canvas_);

    const uint32_t accent = GameAccentRgb(title_id);
    const Rect full{0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight)};
    kit_.Fill(full, 0.0f, Tok::kSurface);

    // Header band: tabs + current place + optional "Game" switch in Secondary Screen mode
    const Rect header{0.0f, 0.0f, static_cast<float>(kWidth), 52.0f};
    kit_.Fill(header, 0.0f, Tok::kSurfaceContainerLow);
    kit_.Line(0.0f, 52.0f, static_cast<float>(kWidth), 52.0f, 1.5f, accent, 0.65f);

    static constexpr std::array<const char*, 4> kTabNames{{"Party", "Bag", "Wild", "Battle"}};
    float tx = 12.0f;
    for (int i = 0; i < 4; ++i) {
        const bool sel = static_cast<int>(state.tab) == i;
        const float tw = kit_.TextWidthSized(14.0f, true, kTabNames[i]) + 22.0f;
        const Rect tr{tx, 10.0f, tx + tw, 42.0f};
        kit_.Fill(tr, 10.0f, sel ? accent : Tok::kSurfaceContainerHigh, sel ? 0.95f : 0.85f);
        kit_.TextSized(tr.Cx(), tr.Cy() + 4.5f, 14.0f, true, sel ? 0x101418u : Tok::kOnSurface,
                       kTabNames[i], 1);
        hits_.push_back({tr, HitKind::Tab, i});
        tx += tw + 6.0f;
    }

    float right_edge = static_cast<float>(kWidth) - 12.0f;
    if (state.secondary_mode) {
        const float gw = 66.0f;
        const Rect gr{right_edge - gw, 10.0f, right_edge, 42.0f};
        kit_.Fill(gr, 10.0f, Tok::kSecondaryContainer);
        kit_.TextSized(gr.Cx(), gr.Cy() + 4.5f, 13.0f, true, Tok::kOnSecondaryContainer, "Game", 1);
        hits_.push_back({gr, HitKind::YieldToGame, 0});
        right_edge -= gw + 10.0f;
    }

    const auto place = db.PlaceName(sample.zone);
    if (!place.empty() && right_edge > tx + 40.0f) {
        std::string place_str(place);
        if (place_str.size() > 24) {
            place_str.resize(23);
            place_str += "...";
        }
        kit_.TextSized(right_edge, 31.0f, 13.0f, false, Tok::kOnSurfaceVariant, place_str, 2);
    }

    const Rect body{14.0f, 62.0f, static_cast<float>(kWidth) - 14.0f,
                    static_cast<float>(kHeight) - 12.0f};

    if (state.tab == CompanionTab::Party) {
        if (state.selected_slot >= 0 &&
            static_cast<std::size_t>(state.selected_slot) < sample.party.size()) {
            DrawSummary(db, sample.party[static_cast<std::size_t>(state.selected_slot)], body,
                        accent);
        } else {
            DrawParty(db, sample, body, accent);
        }
    } else if (state.tab == CompanionTab::Bag) {
        DrawBag(db, sample, state, body, accent);
    } else if (state.tab == CompanionTab::Wild) {
        DrawWild(db, sample, state, body, accent);
    } else {
        DrawBattle(db, battle, body, accent);
    }
}

void PokeDaisyCompanion::DrawParty(const PD::CartDatabase& db, const PD::CompanionSample& sample,
                                   const Rect& area, uint32_t accent) {
    if (sample.party.empty()) {
        kit_.TextMid(area.Cx(), area.Cy(), Type::Body, Tok::kOnSurfaceVariant,
                     "Waiting for live party data...", 1);
        return;
    }
    const float gap = 12.0f;
    const float cw = (area.W() - gap) * 0.5f;
    const float ch = (area.H() - gap * 2.0f) / 3.0f;

    for (std::size_t i = 0; i < std::min<std::size_t>(sample.party.size(), 6u); ++i) {
        const auto& mon = sample.party[i];
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const Rect card{area.x0 + col * (cw + gap), area.y0 + row * (ch + gap),
                        area.x0 + col * (cw + gap) + cw, area.y0 + row * (ch + gap) + ch};
        kit_.Fill(card, 12.0f, Tok::kSurfaceContainer);
        kit_.Stroke(card, 12.0f, 1.0f, i == 0 ? accent : Tok::kOutlineVariant, 0.8f);
        hits_.push_back({card, HitKind::PartySlot, static_cast<int>(i)});

        const std::string name = MonTitle(db, mon);
        kit_.TextSized(card.x0 + 12.0f, card.y0 + 24.0f, 16.0f, true, Tok::kOnSurface, name);
        const std::string lv = "Lv " + std::to_string(mon.level);
        kit_.TextSized(card.x1 - 12.0f, card.y0 + 24.0f, 14.0f, true, accent, lv, 2);

        // Types from RomFS personal table
        if (mon.species < db.personal.size()) {
            const auto& tp = db.personal[mon.species];
            DrawTypePill(card.x0 + 12.0f, card.y0 + 44.0f, tp.type1);
            if (tp.type1 < PD::kTypeCount && tp.type2 != tp.type1 && tp.type2 < PD::kTypeCount) {
                const float w1 =
                    kit_.TextWidthSized(11.0f, true, std::string(PD::kTypeNames[tp.type1])) + 18.0f;
                DrawTypePill(card.x0 + 12.0f + w1, card.y0 + 44.0f, tp.type2);
            }
        }

        // HP bar
        const Rect bar_bg{card.x0 + 12.0f, card.y0 + 64.0f, card.x1 - 12.0f, card.y0 + 74.0f};
        kit_.Fill(bar_bg, 5.0f, Tok::kSurfaceContainerHighest);
        const float frac =
            mon.max_hp > 0 ? std::clamp(static_cast<float>(mon.hp) / mon.max_hp, 0.0f, 1.0f) : 0.0f;
        if (frac > 0.0f) {
            kit_.Fill({bar_bg.x0, bar_bg.y0, bar_bg.x0 + bar_bg.W() * frac, bar_bg.y1}, 5.0f,
                      HpColor(mon.hp, mon.max_hp));
        }

        const std::string hp_txt =
            std::to_string(mon.hp) + " / " + std::to_string(mon.max_hp) + " HP";
        kit_.TextSized(card.x0 + 12.0f, card.y1 - 12.0f, 13.0f, false, Tok::kOnSurfaceVariant,
                       hp_txt);
        if (mon.held_item != 0) {
            kit_.TextSized(card.x1 - 12.0f, card.y1 - 12.0f, 12.0f, false, Tok::kOnSurfaceVariant,
                           ItemOrNum(db, mon.held_item), 2);
        }
    }
}

void PokeDaisyCompanion::DrawSummary(const PD::CartDatabase& db, const PD::PartyMon& mon,
                                     const Rect& area, uint32_t accent) {
    // Back button + header
    const Rect back{area.x0, area.y0, area.x0 + 78.0f, area.y0 + 32.0f};
    kit_.Fill(back, 8.0f, Tok::kSecondaryContainer);
    kit_.TextSized(back.Cx(), back.Cy() + 4.5f, 13.0f, true, Tok::kOnSecondaryContainer, "Back", 1);
    hits_.push_back({back, HitKind::SummaryBack, 0});

    const std::string title = MonTitle(db, mon) + "  Lv " + std::to_string(mon.level);
    kit_.TextSized(back.x1 + 14.0f, area.y0 + 22.0f, 18.0f, true, Tok::kOnSurface, title);

    // Nature + Ability + Held item
    const std::string nat(db.NatureName(mon.nature));
    const std::string abil(db.AbilityName(mon.ability));
    std::string meta;
    if (!nat.empty()) {
        meta += nat;
    }
    if (!abil.empty()) {
        if (!meta.empty()) {
            meta += "  |  ";
        }
        meta += abil;
    }
    if (mon.held_item != 0) {
        if (!meta.empty()) {
            meta += "  |  ";
        }
        meta += ItemOrNum(db, mon.held_item);
    }
    if (!meta.empty()) {
        kit_.TextSized(area.x0, area.y0 + 52.0f, 13.0f, false, Tok::kOnSurfaceVariant, meta);
    }

    // Left column: Moves
    const float mid = area.x0 + area.W() * 0.52f;
    kit_.TextSized(area.x0, area.y0 + 78.0f, 14.0f, true, accent, "Moves");
    float my = area.y0 + 88.0f;
    for (int i = 0; i < 4; ++i) {
        if (mon.moves[i] == 0) {
            continue;
        }
        const Rect mr{area.x0, my, mid - 12.0f, my + 40.0f};
        kit_.Fill(mr, 8.0f, Tok::kSurfaceContainer);
        kit_.TextSized(mr.x0 + 10.0f, mr.y0 + 18.0f, 14.0f, true, Tok::kOnSurface,
                       MoveOrNum(db, mon.moves[i]));
        if (mon.moves[i] < db.moves.size()) {
            const auto& md = db.moves[mon.moves[i]];
            DrawTypePill(mr.x0 + 10.0f, mr.y0 + 30.0f, md.type);
            if (md.power > 0) {
                kit_.TextSized(mr.x1 - 56.0f, mr.y0 + 25.0f, 12.0f, false, Tok::kOnSurfaceVariant,
                               "Pwr " + std::to_string(md.power), 2);
            }
        }
        kit_.TextSized(mr.x1 - 10.0f, mr.y0 + 25.0f, 13.0f, true, Tok::kOnSurface,
                       "PP " + std::to_string(mon.pp[i]), 2);
        my += 46.0f;
    }

    // Right column: Stats + Weaknesses
    kit_.TextSized(mid, area.y0 + 78.0f, 14.0f, true, accent, "Stats");
    const std::array<std::pair<const char*, uint16_t>, 6> stats{{
        {"HP", mon.max_hp},
        {"Atk", mon.stats[0]},
        {"Def", mon.stats[1]},
        {"SpA", mon.stats[3]},
        {"SpD", mon.stats[4]},
        {"Spe", mon.stats[2]},
    }};
    float sy = area.y0 + 96.0f;
    for (int i = 0; i < 6; ++i) {
        const float col_x = mid + (i % 2) * ((area.x1 - mid) * 0.5f);
        const float row_y = sy + (i / 2) * 24.0f;
        kit_.TextSized(col_x, row_y, 13.0f, false, Tok::kOnSurfaceVariant, stats[i].first);
        kit_.TextSized(col_x + 48.0f, row_y, 13.0f, true, Tok::kOnSurface,
                       std::to_string(stats[i].second));
    }

    // Weaknesses & Resistances
    if (mon.species < db.personal.size()) {
        const auto& tp = db.personal[mon.species];
        float wy = sy + 88.0f;
        kit_.TextSized(mid, wy, 14.0f, true, accent, "Weak To");
        wy += 18.0f;
        float px = mid;
        for (uint8_t atk = 0; atk < PD::kTypeCount; ++atk) {
            const int pct = PD::TypeMultiplierPct(atk, tp.type1, tp.type2);
            if (pct >= 200) {
                const float w =
                    kit_.TextWidthSized(11.0f, true, std::string(PD::kTypeNames[atk])) + 16.0f;
                if (px + w > area.x1) {
                    px = mid;
                    wy += 22.0f;
                }
                DrawTypePill(px, wy, atk);
                px += w + 4.0f;
            }
        }
        wy += 32.0f;
        kit_.TextSized(mid, wy, 14.0f, true, accent, "Resists / Immune");
        wy += 18.0f;
        px = mid;
        for (uint8_t atk = 0; atk < PD::kTypeCount; ++atk) {
            const int pct = PD::TypeMultiplierPct(atk, tp.type1, tp.type2);
            if (pct < 100 && wy + 10.0f <= area.y1) {
                const float w =
                    kit_.TextWidthSized(11.0f, true, std::string(PD::kTypeNames[atk])) + 16.0f;
                if (px + w > area.x1) {
                    px = mid;
                    wy += 22.0f;
                }
                if (wy + 10.0f <= area.y1) {
                    DrawTypePill(px, wy, atk);
                    px += w + 4.0f;
                }
            }
        }
    }
}

void PokeDaisyCompanion::DrawBag(const PD::CartDatabase& db, const PD::CompanionSample& sample,
                                 const CompanionViewState& state, const Rect& area,
                                 uint32_t accent) {
    static constexpr std::array<std::pair<const char*, PD::PocketKind>, 5> kPockets{{
        {"Items", PD::PocketKind::Items},
        {"Key", PD::PocketKind::KeyItems},
        {"TMs", PD::PocketKind::TmHm},
        {"Meds", PD::PocketKind::Medicine},
        {"Berries", PD::PocketKind::Berries},
    }};
    float px = area.x0;
    for (const auto& [label, kind] : kPockets) {
        const bool sel = state.bag_pocket == kind;
        const float w = kit_.TextWidthSized(13.0f, true, label) + 20.0f;
        const Rect pr{px, area.y0, px + w, area.y0 + 30.0f};
        kit_.Fill(pr, 8.0f, sel ? accent : Tok::kSurfaceContainerHigh);
        kit_.TextSized(pr.Cx(), pr.Cy() + 4.0f, 13.0f, true, sel ? 0x101418u : Tok::kOnSurface,
                       label, 1);
        hits_.push_back({pr, HitKind::BagPocket, static_cast<int>(kind)});
        px += w + 6.0f;
    }

    std::vector<const PD::BagItem*> filtered;
    for (const auto& item : sample.bag) {
        if (item.pocket == state.bag_pocket) {
            filtered.push_back(&item);
        }
    }
    if (filtered.empty()) {
        kit_.TextMid(area.Cx(), area.Cy() + 16.0f, Type::Body, Tok::kOnSurfaceVariant,
                     "No items in this pocket.", 1);
        return;
    }

    constexpr int kRowsPerPage = 10;
    const int max_scroll = std::max(0, static_cast<int>(filtered.size()) - kRowsPerPage);
    last_max_scroll_ = max_scroll;
    const int start = std::clamp(state.list_scroll, 0, max_scroll);
    float y = area.y0 + 42.0f;
    for (int i = 0; i < kRowsPerPage && start + i < static_cast<int>(filtered.size()); ++i) {
        const auto& item = *filtered[static_cast<std::size_t>(start + i)];
        const Rect row{area.x0, y, area.x1 - 54.0f, y + 32.0f};
        kit_.Fill(row, 6.0f, (i % 2 == 0) ? Tok::kSurfaceContainer : Tok::kSurfaceContainerLow);
        kit_.TextSized(row.x0 + 10.0f, row.Cy() + 4.5f, 14.0f, false, Tok::kOnSurface,
                       ItemOrNum(db, item.id));
        kit_.TextSized(row.x1 - 10.0f, row.Cy() + 4.5f, 14.0f, true, accent,
                       "x" + std::to_string(item.count), 2);
        y += 35.0f;
    }

    if (max_scroll > 0) {
        const Rect up{area.x1 - 44.0f, area.y0 + 42.0f, area.x1, area.y0 + 92.0f};
        const Rect dn{area.x1 - 44.0f, area.y1 - 56.0f, area.x1, area.y1 - 6.0f};
        kit_.Fill(up, 8.0f, Tok::kSurfaceContainerHigh);
        kit_.TextSized(up.Cx(), up.Cy() + 5.0f, 16.0f, true, Tok::kOnSurface, "^", 1);
        hits_.push_back({up, HitKind::ScrollUp, 5});
        kit_.Fill(dn, 8.0f, Tok::kSurfaceContainerHigh);
        kit_.TextSized(dn.Cx(), dn.Cy() + 5.0f, 16.0f, true, Tok::kOnSurface, "v", 1);
        hits_.push_back({dn, HitKind::ScrollDown, 5});
    }
}

void PokeDaisyCompanion::DrawWild(const PD::CartDatabase& db, const PD::CompanionSample& sample,
                                  const CompanionViewState& state, const Rect& area,
                                  uint32_t accent) {
    if (sample.zone >= db.zone_wild.size() || db.zone_wild[sample.zone].empty()) {
        kit_.TextMid(area.Cx(), area.Cy(), Type::Body, Tok::kOnSurfaceVariant,
                     "No wild encounters in this area.", 1);
        return;
    }
    const auto& tables = db.zone_wild[sample.zone];
    struct Line {
        bool heading = false;
        std::string left;
        std::string right;
    };
    std::vector<Line> lines;
    for (const auto& tbl : tables) {
        lines.push_back({true, tbl.method, ""});
        for (const auto& s : tbl.slots) {
            std::string lvl = "Lv " + std::to_string(s.min_level);
            if (s.max_level != s.min_level) {
                lvl += "-" + std::to_string(s.max_level);
            }
            lines.push_back({false, SpeciesOrNum(db, s.species),
                             lvl + "  " + std::to_string(s.percent) + "%"});
        }
    }

    constexpr int kRows = 11;
    const int max_scroll = std::max(0, static_cast<int>(lines.size()) - kRows);
    last_max_scroll_ = max_scroll;
    const int start = std::clamp(state.list_scroll, 0, max_scroll);
    float y = area.y0 + 4.0f;
    for (int i = 0; i < kRows && start + i < static_cast<int>(lines.size()); ++i) {
        const auto& ln = lines[static_cast<std::size_t>(start + i)];
        if (ln.heading) {
            kit_.TextSized(area.x0 + 4.0f, y + 20.0f, 14.0f, true, accent, ln.left);
        } else {
            const Rect r{area.x0, y, area.x1 - 54.0f, y + 30.0f};
            kit_.Fill(r, 6.0f, Tok::kSurfaceContainer);
            kit_.TextSized(r.x0 + 10.0f, r.Cy() + 4.5f, 14.0f, false, Tok::kOnSurface, ln.left);
            kit_.TextSized(r.x1 - 10.0f, r.Cy() + 4.5f, 13.0f, false, Tok::kOnSurfaceVariant,
                           ln.right, 2);
        }
        y += 34.0f;
    }
    if (max_scroll > 0) {
        const Rect up{area.x1 - 44.0f, area.y0 + 8.0f, area.x1, area.y0 + 58.0f};
        const Rect dn{area.x1 - 44.0f, area.y1 - 56.0f, area.x1, area.y1 - 6.0f};
        kit_.Fill(up, 8.0f, Tok::kSurfaceContainerHigh);
        kit_.TextSized(up.Cx(), up.Cy() + 5.0f, 16.0f, true, Tok::kOnSurface, "^", 1);
        hits_.push_back({up, HitKind::ScrollUp, 5});
        kit_.Fill(dn, 8.0f, Tok::kSurfaceContainerHigh);
        kit_.TextSized(dn.Cx(), dn.Cy() + 5.0f, 16.0f, true, Tok::kOnSurface, "v", 1);
        hits_.push_back({dn, HitKind::ScrollDown, 5});
    }
}

void PokeDaisyCompanion::DrawBattle(const PD::CartDatabase& db, const PD::BattleSnapshot& battle,
                                    const Rect& area, uint32_t accent) {
    if (!battle.active || !battle.player || !battle.foe) {
        kit_.TextMid(area.Cx(), area.Cy(), Type::Body, Tok::kOnSurfaceVariant,
                     "Battle Hints appear here during a battle.", 1);
        return;
    }

    const auto& foe = *battle.foe;
    const auto& plr = *battle.player;

    // Foe card at top
    const Rect fcard{area.x0, area.y0, area.x1, area.y0 + 96.0f};
    kit_.Fill(fcard, 12.0f, Tok::kSurfaceContainer);
    kit_.Stroke(fcard, 12.0f, 1.0f, accent, 0.8f);
    kit_.TextSized(fcard.x0 + 14.0f, fcard.y0 + 26.0f, 17.0f, true, Tok::kOnSurface,
                   "Foe: " + SpeciesOrNum(db, foe.species));
    kit_.TextSized(fcard.x1 - 14.0f, fcard.y0 + 26.0f, 15.0f, true, accent,
                   "Lv " + std::to_string(foe.level), 2);

    uint8_t foe_t1 = 0;
    uint8_t foe_t2 = 0;
    bool have_foe_types = false;
    if (foe.species < db.personal.size()) {
        foe_t1 = db.personal[foe.species].type1;
        foe_t2 = db.personal[foe.species].type2;
        have_foe_types = true;
        DrawTypePill(fcard.x0 + 14.0f, fcard.y0 + 48.0f, foe_t1);
        if (foe_t1 < PD::kTypeCount && foe_t2 != foe_t1 && foe_t2 < PD::kTypeCount) {
            const float w1 =
                kit_.TextWidthSized(11.0f, true, std::string(PD::kTypeNames[foe_t1])) + 18.0f;
            DrawTypePill(fcard.x0 + 14.0f + w1, fcard.y0 + 48.0f, foe_t2);
        }
    }

    const Rect fbar{fcard.x0 + 14.0f, fcard.y0 + 70.0f, fcard.x1 - 14.0f, fcard.y0 + 82.0f};
    kit_.Fill(fbar, 6.0f, Tok::kSurfaceContainerHighest);
    const float ffrac =
        foe.max_hp > 0 ? std::clamp(static_cast<float>(foe.hp) / foe.max_hp, 0.0f, 1.0f) : 0.0f;
    if (ffrac > 0.0f) {
        kit_.Fill({fbar.x0, fbar.y0, fbar.x0 + fbar.W() * ffrac, fbar.y1}, 6.0f,
                  HpColor(foe.hp, foe.max_hp));
    }

    // Player's 4 moves in a 2x2 grid with live type-effectiveness badges
    kit_.TextSized(area.x0, fcard.y1 + 24.0f, 15.0f, true, Tok::kOnSurface,
                   SpeciesOrNum(db, plr.species) + "  (" + std::to_string(plr.hp) + "/" +
                       std::to_string(plr.max_hp) + " HP)");

    const float gap = 12.0f;
    const float mw = (area.W() - gap) * 0.5f;
    const float mh = 112.0f;
    const float gy = fcard.y1 + 36.0f;
    for (uint8_t i = 0; i < plr.move_count && i < 4; ++i) {
        const auto& mv = plr.moves[i];
        const int col = i % 2;
        const int row = i / 2;
        const Rect mc{area.x0 + col * (mw + gap), gy + row * (mh + gap),
                      area.x0 + col * (mw + gap) + mw, gy + row * (mh + gap) + mh};
        kit_.Fill(mc, 12.0f, Tok::kSurfaceContainer);
        kit_.TextSized(mc.x0 + 12.0f, mc.y0 + 28.0f, 16.0f, true, Tok::kOnSurface,
                       MoveOrNum(db, mv.id));
        kit_.TextSized(mc.x0 + 12.0f, mc.y1 - 14.0f, 13.0f, false, Tok::kOnSurfaceVariant,
                       "PP " + std::to_string(mv.pp) + "/" + std::to_string(mv.max_pp));

        if (mv.id < db.moves.size()) {
            const auto& md = db.moves[mv.id];
            DrawTypePill(mc.x0 + 12.0f, mc.y0 + 54.0f, md.type);
            if (md.power > 0) {
                kit_.TextSized(mc.x1 - 12.0f, mc.y1 - 14.0f, 13.0f, false, Tok::kOnSurfaceVariant,
                               "Power " + std::to_string(md.power), 2);
            }
            // Effectiveness badge on damaging moves
            if (have_foe_types && md.category != 0) {
                const int pct = PD::TypeMultiplierPct(md.type, foe_t1, foe_t2);
                const std::string eff = EffLabel(pct);
                const float ew = kit_.TextWidthSized(13.0f, true, eff) + 18.0f;
                const Rect er{mc.x1 - 12.0f - ew, mc.y0 + 14.0f, mc.x1 - 12.0f, mc.y0 + 40.0f};
                kit_.Fill(er, 8.0f, EffColor(pct));
                kit_.TextSized(er.Cx(), er.Cy() + 4.5f, 13.0f, true, 0xFFFFFFu, eff, 1);
            }
        }
    }
}

bool PokeDaisyCompanion::OnTap(float u, float v, CompanionViewState& state) const {
    const float x = u * static_cast<float>(kWidth);
    const float y = v * static_cast<float>(kHeight);
    for (const auto& h : hits_) {
        if (x < h.r.x0 || x > h.r.x1 || y < h.r.y0 || y > h.r.y1) {
            continue;
        }
        switch (h.kind) {
        case HitKind::Tab:
            state.tab = static_cast<CompanionTab>(h.arg);
            state.selected_slot = -1;
            state.list_scroll = 0;
            return true;
        case HitKind::PartySlot:
            state.selected_slot = h.arg;
            return true;
        case HitKind::SummaryBack:
            state.selected_slot = -1;
            return true;
        case HitKind::BagPocket:
            state.bag_pocket = static_cast<PD::PocketKind>(h.arg);
            state.list_scroll = 0;
            return true;
        case HitKind::ScrollUp:
            state.list_scroll = std::max(0, state.list_scroll - h.arg);
            return true;
        case HitKind::ScrollDown:
            state.list_scroll = std::min(last_max_scroll_, state.list_scroll + h.arg);
            return true;
        case HitKind::YieldToGame:
            state.user_yield_requested = true;
            return true;
        }
    }
    return false;
}

} // namespace FrameXr::Menu
