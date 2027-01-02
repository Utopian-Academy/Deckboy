// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

// app_routing_map.ipp -- THE ROUTING MAP: where every playlist, layer and
// output goes, on one page.
//
// Roadmap: "A routing map: tap a deck's 'to Out 1' tag to see where every
// deck, layer and output goes." The routing menu behind the tag already lists
// each output's stack, but one playlist at a time and as a menu. The map is
// the whole show at once, over the programme monitor like INFO: the playlists
// on the left, the outputs in the middle with their stack bottom first, and on
// the right what each output leaves as (a screen, NDI, SDI, ST 2110, Spout, a
// stream or recording, the Web Monitor). A line joins each playlist to each
// output it reaches. A playlist that reaches nothing, and an output nothing
// reaches, are drawn as warnings, because a black output is the fault this
// exists to explain.
//
// Opened from the routing menu ("see the whole routing map"), by remote
// (ROUTES OPEN|CLOSE|TOGGLE; ROUTES alone answers the same map as text), and
// closed by Esc or a click. Theme colours only.

  bool routingMapOpen_ = false;

  // Where output `o` goes, in short words, in the order a crew would ask:
  // the screen first, then the feeds.
  std::vector<std::string> outputDestinations(int o) const {
    std::vector<std::string> out;
    if (o < 0 || o >= static_cast<int>(project_.outputs.size())) return out;
    const OutputTarget& t = project_.outputs[static_cast<std::size_t>(o)];
    const std::string type = normalizeOutputType(t.outputType);
    const std::string protocol = normalizeOutputStreamProtocol(t.streamProtocol);
    if (type == "stream") {
      // A destination of its own: it carries another output's picture.
      const int from = t.mirrorSourceOutputIndex;
      out.push_back(outputStreamProtocolIsWeb(protocol) ? std::string("Web Monitor")
                    : outputStreamProtocolIsFile(protocol) ? std::string("recording")
                    : "stream " + toUpper(protocol));
      if (from >= 0 && from < static_cast<int>(project_.outputs.size()) && from != o) {
        out.push_back("SOURCE: " + outputLabel(from));   // "label: value", translated by its label
      }
    } else if (t.noScreen) {
      out.push_back("no screen");
    } else {
      out.push_back("Screen: " + std::to_string(t.displayIndex + 1));
    }
    if (t.ndiEnabled) out.push_back(t.ndiSourceName.empty() ? std::string("NDI") : "NDI " + t.ndiSourceName);
    if (t.deckLinkEnabled) out.push_back("SDI");
    if (t.st2110Enabled) out.push_back("ST 2110");
    if (t.spoutEnabled) out.push_back("Spout");
    if (type != "stream" && t.streamEnabled) {
      out.push_back(outputStreamProtocolIsWeb(protocol) ? std::string("Web Monitor")
                    : outputStreamProtocolIsFile(protocol) ? std::string("recording")
                    : "stream " + toUpper(protocol));
    }
    return out;
  }

  // What the output draws, when it is not the programme.
  std::string outputViewWord(int o) const {
    if (o < 0 || o >= static_cast<int>(project_.outputs.size())) return {};
    const std::string type = normalizeOutputType(project_.outputs[static_cast<std::size_t>(o)].outputType);
    return type == "presenter" ? std::string("PRESENTER VIEW") : type == "prompter" ? std::string("PROMPTER")
         : type == "multiview" ? std::string("MULTIVIEW") : type == "scopes" ? std::string("SCOPES")
         : type == "stream" ? std::string("STREAM") : std::string();
  }

  // An output's stack, bottom first: {deck, role} where role 0 is the base.
  std::vector<std::pair<int, int>> outputStack(int o) const {
    std::vector<std::pair<int, int>> stack;
    if (o < 0 || o >= static_cast<int>(project_.outputs.size())) return stack;
    const OutputTarget& t = project_.outputs[static_cast<std::size_t>(o)];
    const std::string type = normalizeOutputType(t.outputType);
    // Only an output that draws the programme composites playlists.
    if (type == "scopes" || type == "stream" || type == "multiview") return stack;
    if (t.hostDeckIndex >= 0 && t.hostDeckIndex < static_cast<int>(project_.decks.size())) {
      stack.push_back({t.hostDeckIndex, 0});
    }
    for (std::size_t i = 0; i < t.layerDecks.size(); ++i) {
      const int d = t.layerDecks[i].deckIndex;
      if (d >= 0 && d < static_cast<int>(project_.decks.size())) stack.push_back({d, static_cast<int>(i) + 1});
    }
    return stack;
  }

  static std::string routeRoleWord(int role) {
    return role == 0 ? std::string("base") : "over " + layerLetter(role);
  }

  // ROUTES: the map as text. "deck 1 Name -> out 1 base, out 2 over A |
  // out 1 Name [view] <- base deck 1, over A deck 2 -> screen 1, NDI x".
  std::string routingMapText() const {
    std::string text;
    for (int d = 0; d < static_cast<int>(project_.decks.size()); ++d) {
      std::string reach;
      for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
        for (const auto& [deck, role] : outputStack(o)) {
          if (deck == d) reach += (reach.empty() ? "" : ", ") + std::string("out ") + std::to_string(o + 1) + " " + routeRoleWord(role);
        }
      }
      text += (text.empty() ? "" : " | ") + std::string("deck ") + std::to_string(d + 1) + " " + deckLabel(d) +
              " -> " + (deckIsPhone(d) ? std::string("the phone") : reach.empty() ? std::string("no output") : reach);
    }
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      std::string from;
      for (const auto& [deck, role] : outputStack(o)) {
        from += (from.empty() ? "" : ", ") + routeRoleWord(role) + " deck " + std::to_string(deck + 1);
      }
      std::string to;
      for (const std::string& dest : outputDestinations(o)) to += (to.empty() ? "" : ", ") + dest;
      const std::string view = outputViewWord(o);
      text += " | out " + std::to_string(o + 1) + " " + outputLabel(o) + (view.empty() ? "" : " [" + toLower(view) + "]") +
              (project_.outputs[static_cast<std::size_t>(o)].enabled ? "" : " (off)") +
              (from.empty() ? "" : " <- " + from) + " -> " + to;
    }
    return text;
  }

  // ROUTES [OPEN | CLOSE | TOGGLE]: the map, as text, and over the monitor.
  void handleRoutesCommand(const std::vector<std::string>& parts) {
    const std::string sub = parts.size() > 1 ? toUpper(parts[1]) : std::string();
    if (sub == "OPEN") routingMapOpen_ = true;
    else if (sub == "CLOSE") routingMapOpen_ = false;
    else if (sub == "TOGGLE") routingMapOpen_ = !routingMapOpen_;
    else if (!sub.empty()) {
      failRemoteCommand("ROUTES: OPEN, CLOSE, TOGGLE or nothing");
      return;
    }
    remoteCommandDetail_ = std::string("open=") + (routingMapOpen_ ? "1" : "0") + " | " + routingMapText();
  }

  // Over the monitor: three columns, a box a playlist and an output, a line
  // for each route.
  // The map as a card over the whole window: a shade over the desk, then the
  // card, as wide as reads well and as tall as the longest column needs.
  void renderRoutingMap(int width, int height) {
    if (!routingMapOpen_ || width <= 0 || height <= 0) return;
    coverHoverTips();
    SDL_Color scrim = pal.shellShadow;
    scrim.a = 215;
    Primitives::fillRect(controlRenderer_, SDL_Rect {0, 0, width, height}, scrim);
    const int margin = uiScaled(24);
    const int lineH = std::max(uiScaled(14), textLineHeight(fontSmall_) + uiScaled(2));
    int deckRows = 0, outRows = 0;
    for (std::size_t d = 0; d < project_.decks.size(); ++d) deckRows += lineH + uiScaled(12);
    for (int o = 0; o < static_cast<int>(project_.outputs.size()); ++o) {
      outRows += (1 + std::max<int>(1, static_cast<int>(outputStack(o).size()))) * lineH + uiScaled(12);
    }
    const int want = uiScaled(16) + lineH * 2 + uiScaled(10) + std::max(deckRows, outRows);
    SDL_Rect card;
    card.w = std::min(width - margin * 2, uiScaled(960));
    card.h = std::min(height - margin * 2, std::max(want, uiScaled(160)));
    card.x = (width - card.w) / 2;
    card.y = (height - card.h) / 2;
    drawUIPanel(card, pal.deep, pal.buttonBezel, pal.mid);
    drawRoutingMap(card);
  }

  void drawRoutingMap(const SDL_Rect& area) {
    if (!routingMapOpen_ || area.w <= 0 || area.h <= 0) return;
    const int decks = static_cast<int>(project_.decks.size());
    const int outputs = static_cast<int>(project_.outputs.size());
    TTF_Font* font = fontSmall_;
    const int pad = uiScaled(8);
    const int lineH = std::max(uiScaled(14), textLineHeight(font) + uiScaled(2));
    const int gap = uiScaled(28);                       // room for the route lines
    const int colW = (area.w - pad * 2 - gap * 2) / 3;
    const int xDeck = area.x + pad;
    const int xOut = xDeck + colW + gap;
    const int xDest = xOut + colW + gap;
    int y = area.y + pad;
    static const char* kHeads[3] = {"PLAYLISTS", "OUTPUTS", "GOES OUT AS"};
    for (int c = 0; c < 3; ++c) {
      drawTextSafe(controlRenderer_, font, SDL_Rect {area.x + pad + c * (colW + gap), y, colW, lineH}, kHeads[c], pal.light);
    }
    y += lineH + uiScaled(4);
    const int top = y;
    const int bottom = area.y + area.h - lineH - uiScaled(6);   // the closing line keeps its room

    // OUTPUT BOXES first: each as tall as its stack (one line a layer, at least
    // one), so the playlists can be placed after.
    std::vector<SDL_Rect> outBoxes(static_cast<std::size_t>(outputs));
    std::vector<std::vector<std::pair<int, int>>> stacks(static_cast<std::size_t>(outputs));
    {
      int oy = top;
      for (int o = 0; o < outputs; ++o) {
        stacks[static_cast<std::size_t>(o)] = outputStack(o);
        const int rows = 1 + std::max<int>(1, static_cast<int>(stacks[static_cast<std::size_t>(o)].size()));
        const int h = rows * lineH + uiScaled(6);
        outBoxes[static_cast<std::size_t>(o)] = SDL_Rect {xOut, oy, colW, std::min(h, std::max(lineH, bottom - oy))};
        oy += h + uiScaled(6);
      }
    }
    // PLAYLIST BOXES, spread down the same height.
    std::vector<SDL_Rect> deckBoxes(static_cast<std::size_t>(decks));
    {
      const int h = lineH + uiScaled(6);
      for (int d = 0; d < decks; ++d) deckBoxes[static_cast<std::size_t>(d)] = SDL_Rect {xDeck, top + d * (h + uiScaled(6)), colW, h};
    }

    // THE LINES, under the boxes: from a playlist's right edge to the row of
    // the output that holds it.
    std::vector<bool> deckReaches(static_cast<std::size_t>(decks), false);
    for (int o = 0; o < outputs; ++o) {
      const auto& stack = stacks[static_cast<std::size_t>(o)];
      for (std::size_t r = 0; r < stack.size(); ++r) {
        const int d = stack[r].first;
        deckReaches[static_cast<std::size_t>(d)] = true;
        const SDL_Rect& from = deckBoxes[static_cast<std::size_t>(d)];
        const SDL_Rect& to = outBoxes[static_cast<std::size_t>(o)];
        const float x1 = static_cast<float>(from.x + from.w), y1 = static_cast<float>(from.y + from.h / 2);
        const float x2 = static_cast<float>(to.x), y2 = static_cast<float>(to.y + uiScaled(3) + lineH * (1 + static_cast<int>(r)) + lineH / 2);
        if (from.y + from.h > bottom || y2 > bottom) continue;
        SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b, 255);
        // Each playlist turns down at its own x, so two lines never share
        // a vertical and read as one.
        const float mx = x1 + (x2 - x1) * static_cast<float>(d + 1) / static_cast<float>(decks + 1);
        SDL_RenderLine(controlRenderer_, x1, y1, mx, y1);
        SDL_RenderLine(controlRenderer_, mx, y1, mx, y2);
        SDL_RenderLine(controlRenderer_, mx, y2, x2, y2);
      }
    }

    // The boxes and their words.
    for (int d = 0; d < decks; ++d) {
      const SDL_Rect& box = deckBoxes[static_cast<std::size_t>(d)];
      if (box.y + box.h > bottom) break;
      const bool phone = deckIsPhone(d);
      const bool lost = !phone && !deckReaches[static_cast<std::size_t>(d)];
      const PaletteNotice warn = paletteNotice(true);
      drawUIPanel(box, lost ? warn.fill : pal.tile, lost ? warn.border : pal.buttonBezel, pal.mid);
      const std::string label = std::to_string(d + 1) + "  " + deckLabel(d) +
                                (phone ? "   (the phone)" : lost ? "   (no output)" : "");
      drawTextSafe(controlRenderer_, font, SDL_Rect {box.x + uiScaled(6), box.y + uiScaled(3), box.w - uiScaled(12), lineH},
                   label, lost ? warn.ink : pal.fg);
    }
    for (int o = 0; o < outputs; ++o) {
      const SDL_Rect& box = outBoxes[static_cast<std::size_t>(o)];
      if (box.y + lineH > bottom) break;
      const OutputTarget& t = project_.outputs[static_cast<std::size_t>(o)];
      const auto& stack = stacks[static_cast<std::size_t>(o)];
      const std::string view = outputViewWord(o);
      const bool empty = stack.empty() && view.empty();
      const PaletteNotice warn = paletteNotice(true);
      drawUIPanel(box, empty ? warn.fill : pal.tile, empty ? warn.border : pal.buttonBezel, pal.mid);
      const SDL_Color ink = empty ? warn.ink : pal.fg;
      std::string title = deckboy::core::i18n::format("Out {1}", {std::to_string(o + 1)}) + "  " + outputLabel(o);
      if (!view.empty()) title += "  " + view;
      if (!t.enabled) title += "  (off)";
      int ry = box.y + uiScaled(3);
      drawTextSafe(controlRenderer_, font, SDL_Rect {box.x + uiScaled(6), ry, box.w - uiScaled(12), lineH}, title, ink);
      ry += lineH;
      if (stack.empty()) {
        const std::string what = view.empty() ? std::string("nothing reaches it") : std::string("draws its own picture");
        drawTextSafe(controlRenderer_, font, SDL_Rect {box.x + uiScaled(14), ry, box.w - uiScaled(20), lineH}, what,
                     empty ? warn.ink : pal.fgSoft);
      }
      for (const auto& [deck, role] : stack) {
        if (ry + lineH > box.y + box.h) break;
        drawTextSafe(controlRenderer_, font, SDL_Rect {box.x + uiScaled(14), ry, box.w - uiScaled(20), lineH},
                     routeRoleWord(role) + ": " + deckLabel(deck), pal.fgSoft);
        ry += lineH;
      }
      // Where it leaves, beside it, one line each.
      int dy = box.y + uiScaled(3);
      for (const std::string& dest : outputDestinations(o)) {
        if (dy + lineH > box.y + box.h + lineH * 2 || dy + lineH > bottom) break;
        drawTextSafe(controlRenderer_, font, SDL_Rect {xDest, dy, colW, lineH}, dest, t.enabled ? pal.fg : pal.inkSoft);
        dy += lineH;
      }
      // An arrow from the output to where it goes.
      SDL_SetRenderDrawColor(controlRenderer_, pal.mid.r, pal.mid.g, pal.mid.b, 255);
      const float ay = static_cast<float>(box.y + uiScaled(3) + lineH / 2);
      SDL_RenderLine(controlRenderer_, static_cast<float>(box.x + box.w), ay, static_cast<float>(xDest - uiScaled(4)), ay);
    }
    drawTextSafe(controlRenderer_, font, SDL_Rect {area.x + pad, area.y + area.h - lineH - uiScaled(2), area.w - pad * 2, lineH},
                 "click or Esc to close", pal.light);
  }
