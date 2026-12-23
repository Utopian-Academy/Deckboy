#pragma once
// ── A SCOREBOARD'S DATA, AS NAMED FIELDS ────────────────────────────────────
//
// Live scores, clocks and fouls reach a graphics machine as a small document
// that something else keeps up to date: a scoreboard OCR tool (OSO, ScoreSight)
// writing XML or JSON to a file or serving it on a web address, a scoreboard
// console's software writing a file, a script. Their shapes differ, so this
// reads any of the common ones into one flat set of named fields:
//
//   JSON  {"Home Score": "2", "Clock": "12:34"}           (Sportzcast-style keys)
//         {"home": {"score": 2}}  -> "home.score" and "score"
//         [{"name": "Home Score", "text": "2"}, ...]       (ScoreSight's /json)
//   XML   <HomeScore>2</HomeScore>, <field name="Clock">12:34</field>,
//         <data HomeScore="2"/>                            (vMix data sources)
//   CSV   Name,Text,... rows (ScoreSight's output) or a header row and a value row
//   text  Home Score = 2  /  Clock: 12:34, one per line
//
// A field is looked up by its name with case, spaces and punctuation ignored
// ("Home Score", "home_score" and "HOMESCORE" are one field), and "away",
// "guest" and "visitor" stand for each other, as do "clock" and "time", since
// every scoreboard calls them something else.
//
// Text cues and lower thirds use them as {{Home Score}}: expand() puts the
// field's current value there, and leaves nothing for a field the feed has not
// sent. Pure and header-only; the app does the reading (app_score_feed.ipp).

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace deckboy::scorefeed {

// The key a field is found by: letters and digits, lower case.
inline std::string normalizeKey(const std::string& name) {
  std::string out;
  for (unsigned char c : name) {
    if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
  }
  return out;
}

struct Fields {
  std::map<std::string, std::string> values;   // normalized key -> value
  std::map<std::string, std::string> names;    // normalized key -> the name as the feed spelt it
  void set(const std::string& name, const std::string& value) {
    const std::string key = normalizeKey(name);
    if (key.empty()) return;
    values[key] = value;
    if (!names.count(key)) names[key] = name;
  }
  bool empty() const { return values.empty(); }
};

namespace detail {

inline std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// ── JSON: a small reader that only flattens. ────────────────────────────────
struct Json {
  const std::string& s;
  std::size_t i = 0;
  Fields& out;
  int depth = 0;
  void ws() { while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i; }
  bool str(std::string& v) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    v.clear();
    while (i < s.size() && s[i] != '"') {
      char c = s[i++];
      if (c == '\\' && i < s.size()) {
        const char e = s[i++];
        switch (e) {
          case 'n': c = '\n'; break;
          case 't': c = '\t'; break;
          case 'r': c = '\r'; break;
          case 'u':   // keep ASCII; anything else becomes '?'
            if (i + 4 <= s.size()) {
              const unsigned long code = std::strtoul(s.substr(i, 4).c_str(), nullptr, 16);
              c = code < 0x80 ? static_cast<char>(code) : '?';
              i += 4;
            }
            break;
          default: c = e; break;
        }
      }
      v += c;
    }
    if (i >= s.size()) return false;
    ++i;
    return true;
  }
  // A scalar as text: a string, a number, true/false/null.
  bool scalar(std::string& v) {
    ws();
    if (i < s.size() && s[i] == '"') return str(v);
    const std::size_t a = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    v = s.substr(a, i - a);
    if (v == "null") v.clear();
    return i > a;
  }
  // Reads a value at `path`; a leaf is set under its own name and its path.
  bool value(const std::string& name, const std::string& path) {
    ws();
    if (i >= s.size() || ++depth > 32) return false;
    bool ok = true;
    if (s[i] == '{') {
      ++i;
      std::map<std::string, std::string> leaves;   // for a {name, text} pair
      ws();
      if (i < s.size() && s[i] == '}') { ++i; --depth; return true; }
      while (ok && i < s.size()) {
        ws();
        std::string key;
        if (!str(key)) return false;
        ws();
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        ws();
        if (i < s.size() && (s[i] == '{' || s[i] == '[')) {
          ok = value(key, path.empty() ? key : path + "." + key);
        } else {
          std::string v;
          ok = scalar(v);
          leaves[normalizeKey(key)] = v;
          out.set(key, v);
          if (!path.empty()) out.set(path + "." + key, v);
        }
        ws();
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == '}') { ++i; break; }
        return false;
      }
      // {"name": "Home Score", "text": "2"} -- ScoreSight's items.
      const auto nameAt = leaves.find("name");
      if (nameAt != leaves.end() && !nameAt->second.empty()) {
        for (const char* k : {"text", "value", "val", "data"}) {
          if (const auto v = leaves.find(k); v != leaves.end()) {
            out.set(nameAt->second, v->second);
            break;
          }
        }
      }
    } else if (s[i] == '[') {
      ++i;
      int index = 0;
      ws();
      if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
      while (ok && i < s.size()) {
        ws();
        const std::string here = path + "." + std::to_string(index);
        if (i < s.size() && (s[i] == '{' || s[i] == '[')) {
          ok = value(name, here);
        } else {
          std::string v;
          ok = scalar(v);
          out.set(here, v);
        }
        ++index;
        ws();
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == ']') { ++i; break; }
        return false;
      }
    } else {
      std::string v;
      ok = scalar(v);
      if (!name.empty()) out.set(name, v);
    }
    --depth;
    return ok;
  }
};

inline std::string xmlUnescape(std::string v) {
  static const std::pair<const char*, const char*> kEntities[] = {
    {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
  for (const auto& [from, to] : kEntities) {
    for (std::size_t at = v.find(from); at != std::string::npos; at = v.find(from, at + 1)) {
      v.replace(at, std::char_traits<char>::length(from), to);
    }
  }
  return v;
}

// Attributes of a start tag's body (after the tag name).
inline std::map<std::string, std::string> xmlAttributes(const std::string& body) {
  std::map<std::string, std::string> attrs;
  std::size_t i = 0;
  while (i < body.size()) {
    while (i < body.size() && (std::isspace(static_cast<unsigned char>(body[i])) || body[i] == '/')) ++i;
    const std::size_t a = i;
    while (i < body.size() && body[i] != '=' && !std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    const std::string key = body.substr(a, i - a);
    while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    if (i >= body.size() || body[i] != '=') { if (i == a) ++i; continue; }
    ++i;
    while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    if (i >= body.size() || (body[i] != '"' && body[i] != '\'')) continue;
    const char q = body[i++];
    const std::size_t end = body.find(q, i);
    if (end == std::string::npos) break;
    if (!key.empty()) attrs[key] = xmlUnescape(body.substr(i, end - i));
    i = end + 1;
  }
  return attrs;
}

inline void parseXml(const std::string& s, Fields& out) {
  // Leaf elements: <Tag ...>text</Tag>. Attributes of every element too.
  std::size_t i = 0;
  while ((i = s.find('<', i)) != std::string::npos) {
    if (s.compare(i, 4, "<!--") == 0) {
      const std::size_t e = s.find("-->", i);
      if (e == std::string::npos) return;
      i = e + 3;
      continue;
    }
    if (i + 1 < s.size() && (s[i + 1] == '?' || s[i + 1] == '/' || s[i + 1] == '!')) { ++i; continue; }
    const std::size_t close = s.find('>', i);
    if (close == std::string::npos) return;
    std::string inner = s.substr(i + 1, close - i - 1);
    const bool selfClosing = !inner.empty() && inner.back() == '/';
    std::size_t nameEnd = 0;
    while (nameEnd < inner.size() && !std::isspace(static_cast<unsigned char>(inner[nameEnd])) && inner[nameEnd] != '/') ++nameEnd;
    const std::string tag = inner.substr(0, nameEnd);
    const auto attrs = xmlAttributes(inner.substr(nameEnd));
    for (const auto& [k, v] : attrs) {
      if (normalizeKey(k) != "name") out.set(k, v);
    }
    i = close + 1;
    if (selfClosing) {
      // <item name="Clock" value="12:34"/>
      if (const auto n = attrs.find("name"); n != attrs.end()) {
        for (const char* k : {"value", "text", "val"}) {
          if (const auto v = attrs.find(k); v != attrs.end()) { out.set(n->second, v->second); break; }
        }
      }
      continue;
    }
    // A leaf: no child element before its own end tag.
    const std::size_t next = s.find('<', i);
    if (next == std::string::npos) return;
    if (s.compare(next, 2 + tag.size(), "</" + tag) == 0) {
      const std::string text = xmlUnescape(trim(s.substr(i, next - i)));
      if (const auto n = attrs.find("name"); n != attrs.end()) {
        out.set(n->second, text);            // <field name="Clock">12:34</field>
      } else {
        out.set(tag, text);                  // <Clock>12:34</Clock>
      }
    }
  }
}

inline std::vector<std::string> csvRow(const std::string& line) {
  std::vector<std::string> cells;
  std::string cell;
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') { cell += '"'; ++i; }
      else if (c == '"') quoted = false;
      else cell += c;
    } else if (c == '"') {
      quoted = true;
    } else if (c == ',') {
      cells.push_back(trim(cell));
      cell.clear();
    } else {
      cell += c;
    }
  }
  cells.push_back(trim(cell));
  return cells;
}

inline std::vector<std::string> lines(const std::string& s) {
  std::vector<std::string> out;
  std::size_t a = 0;
  while (a <= s.size()) {
    std::size_t b = s.find('\n', a);
    if (b == std::string::npos) b = s.size();
    std::string line = s.substr(a, b - a);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!trim(line).empty()) out.push_back(line);
    a = b + 1;
  }
  return out;
}

inline bool parseCsv(const std::string& s, Fields& out) {
  const auto rows = lines(s);
  if (rows.size() < 2) return false;
  const auto header = csvRow(rows[0]);
  if (header.size() < 2) return false;
  int nameCol = -1, valueCol = -1;
  for (int c = 0; c < static_cast<int>(header.size()); ++c) {
    const std::string k = normalizeKey(header[static_cast<std::size_t>(c)]);
    if (k == "name" && nameCol < 0) nameCol = c;
    if ((k == "text" || k == "value") && valueCol < 0) valueCol = c;
  }
  if (nameCol >= 0 && valueCol >= 0) {
    // Name,Text,... -- one field to a row (ScoreSight).
    for (std::size_t r = 1; r < rows.size(); ++r) {
      const auto row = csvRow(rows[r]);
      if (static_cast<int>(row.size()) > std::max(nameCol, valueCol)) {
        out.set(row[static_cast<std::size_t>(nameCol)], row[static_cast<std::size_t>(valueCol)]);
      }
    }
    return true;
  }
  // A header row and a row of values.
  const auto values = csvRow(rows[1]);
  for (std::size_t c = 0; c < header.size() && c < values.size(); ++c) out.set(header[c], values[c]);
  return true;
}

inline void parseLines(const std::string& s, Fields& out) {
  for (const auto& line : lines(s)) {
    const std::size_t eq = line.find('=');
    const std::size_t colon = line.find(':');
    // "Clock: 12:34" splits at the first colon; "Clock=12:34" at the equals.
    const std::size_t at = eq != std::string::npos ? eq : colon;
    if (at == std::string::npos || at == 0) continue;
    out.set(trim(line.substr(0, at)), trim(line.substr(at + 1)));
  }
}

}  // namespace detail

// Reads a feed's document, whichever of the shapes above it is.
inline Fields parse(const std::string& text) {
  Fields out;
  std::size_t first = 0;
  while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
  if (first < text.size() && text.compare(first, 3, "\xEF\xBB\xBF") == 0) first += 3;   // a byte-order mark
  if (first >= text.size()) return out;
  const char c = text[first];
  if (c == '{' || c == '[') {
    const std::string body = text.substr(first);
    detail::Json reader {body, 0, out};
    reader.value("", "");
  } else if (c == '<') {
    detail::parseXml(text.substr(first), out);
  } else {
    const auto rows = detail::lines(text);
    if (rows.size() >= 2 && rows[0].find(',') != std::string::npos && rows[0].find('=') == std::string::npos) {
      detail::parseCsv(text, out);
    } else {
      detail::parseLines(text, out);
    }
  }
  return out;
}

// The names a field may go by: the key itself, then with away/guest/visitor
// and clock/time swapped.
inline std::vector<std::string> keyVariants(const std::string& key) {
  std::vector<std::string> out {key};
  static const std::vector<std::vector<std::string>> kSame = {
    {"away", "guest", "visitor", "visiting"}, {"clock", "time", "gameclock"}, {"period", "half", "quarter", "qtr"}};
  for (const auto& group : kSame) {
    for (const auto& word : group) {
      const std::size_t at = key.find(word);
      if (at == std::string::npos) continue;
      for (const auto& other : group) {
        if (other == word) continue;
        std::string swapped = key;
        swapped.replace(at, word.size(), other);
        out.push_back(swapped);
      }
    }
  }
  return out;
}

inline bool lookup(const Fields& fields, const std::string& name, std::string& value) {
  for (const auto& key : keyVariants(normalizeKey(name))) {
    if (const auto it = fields.values.find(key); it != fields.values.end()) {
      value = it->second;
      return true;
    }
  }
  return false;
}

inline bool hasPlaceholders(const std::string& text) { return text.find("{{") != std::string::npos; }

// {{Home Score}} -> the field's value; a field the feed has not sent -> "".
inline std::string expand(const std::string& text, const Fields& fields) {
  if (!hasPlaceholders(text)) return text;
  std::string out;
  std::size_t i = 0;
  while (i < text.size()) {
    const std::size_t open = text.find("{{", i);
    if (open == std::string::npos) { out += text.substr(i); break; }
    const std::size_t close = text.find("}}", open + 2);
    if (close == std::string::npos) { out += text.substr(i); break; }
    out += text.substr(i, open - i);
    std::string value;
    if (lookup(fields, text.substr(open + 2, close - open - 2), value)) out += value;
    i = close + 2;
  }
  return out;
}

// The fields a text asks for, as written, for saying which are missing.
inline std::vector<std::string> placeholders(const std::string& text) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while ((i = text.find("{{", i)) != std::string::npos) {
    const std::size_t close = text.find("}}", i + 2);
    if (close == std::string::npos) break;
    out.push_back(text.substr(i + 2, close - i - 2));
    i = close + 2;
  }
  return out;
}

}  // namespace deckboy::scorefeed
