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
inline void appendUtf8(std::string& out, unsigned long code) {
  if (code <= 0x7f) {
    out += static_cast<char>(code);
  } else if (code <= 0x7ff) {
    out += static_cast<char>(0xc0 | (code >> 6));
    out += static_cast<char>(0x80 | (code & 0x3f));
  } else if (code <= 0xffff) {
    out += static_cast<char>(0xe0 | (code >> 12));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (code & 0x3f));
  } else {
    out += static_cast<char>(0xf0 | (code >> 18));
    out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (code & 0x3f));
  }
}

struct Json {
  const std::string& s;
  std::size_t i = 0;
  Fields& out;
  int depth = 0;

  void ws() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
  }
  bool take(char c) {
    if (i >= s.size() || s[i] != c) return false;
    ++i;
    return true;
  }
  bool hex4(unsigned long& code) {
    code = 0;
    if (s.size() - i < 4) return false;
    for (int n = 0; n < 4; ++n) {
      const char c = s[i++];
      int digit;
      if (c >= '0' && c <= '9') digit = c - '0';
      else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
      else return false;
      code = (code << 4) | static_cast<unsigned long>(digit);
    }
    return true;
  }
  bool unicode(std::string& v) {
    unsigned long code;
    if (!hex4(code)) return false;
    if (code >= 0xd800 && code <= 0xdbff) {
      // An astral character is a high and low UTF-16 surrogate, in that order.
      unsigned long low;
      if (!take('\\') || !take('u') || !hex4(low) || low < 0xdc00 || low > 0xdfff) return false;
      code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
    } else if (code >= 0xdc00 && code <= 0xdfff) {
      return false;
    }
    appendUtf8(v, code);
    return true;
  }
  bool str(std::string& v) {
    if (!take('"')) return false;
    v.clear();
    while (i < s.size()) {
      const unsigned char c = static_cast<unsigned char>(s[i++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') {
        v += static_cast<char>(c);
        continue;
      }
      if (i >= s.size()) return false;
      switch (s[i++]) {
        case '"': v += '"'; break;
        case '\\': v += '\\'; break;
        case '/': v += '/'; break;
        case 'b': v += '\b'; break;
        case 'f': v += '\f'; break;
        case 'n': v += '\n'; break;
        case 't': v += '\t'; break;
        case 'r': v += '\r'; break;
        case 'u': if (!unicode(v)) return false; break;
        default: return false;
      }
    }
    return false;
  }
  bool digits() {
    const std::size_t start = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    return i != start;
  }
  // A scalar as text: a string, a JSON number, true/false/null.
  bool scalar(std::string& v) {
    ws();
    if (i < s.size() && s[i] == '"') return str(v);
    const std::size_t start = i;
    for (const char* literal : {"true", "false", "null"}) {
      const std::size_t length = std::char_traits<char>::length(literal);
      if (s.compare(i, length, literal) == 0) {
        i += length;
        v = std::string(literal) == "null" ? std::string() : std::string(literal);
        return true;
      }
    }
    take('-');
    if (!take('0') && !digits()) return false;
    if (take('.') && !digits()) return false;
    if (take('e') || take('E')) {
      if (!take('+')) take('-');
      if (!digits()) return false;
    }
    v = s.substr(start, i - start);
    return true;
  }
  // Reads a value at `path`; a leaf is set under its own name and its path.
  bool value(const std::string& name, const std::string& path) {
    ws();
    if (i >= s.size() || ++depth > 32) return false;
    if (take('{')) {
      std::map<std::string, std::string> leaves;   // for a {name, text} pair
      ws();
      if (!take('}')) {
        for (;;) {
          ws();
          std::string key;
          if (!str(key)) return false;
          ws();
          if (!take(':')) return false;
          ws();
          if (i < s.size() && (s[i] == '{' || s[i] == '[')) {
            if (!value(key, path.empty() ? key : path + "." + key)) return false;
          } else {
            std::string v;
            if (!scalar(v)) return false;
            leaves[normalizeKey(key)] = v;
            out.set(key, v);
            if (!path.empty()) out.set(path + "." + key, v);
          }
          ws();
          if (take('}')) break;
          if (!take(',')) return false;
        }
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
    } else if (take('[')) {
      int index = 0;
      ws();
      if (!take(']')) {
        for (;;) {
          ws();
          const std::string here = path + "." + std::to_string(index);
          if (i < s.size() && (s[i] == '{' || s[i] == '[')) {
            if (!value(name, here)) return false;
          } else {
            std::string v;
            if (!scalar(v)) return false;
            out.set(here, v);
          }
          ++index;
          ws();
          if (take(']')) break;
          if (!take(',')) return false;
        }
      }
    } else {
      std::string v;
      if (!scalar(v)) return false;
      if (!name.empty()) out.set(name, v);
    }
    --depth;
    return true;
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
inline bool xmlAttributes(const std::string& body, std::map<std::string, std::string>& attrs) {
  std::size_t i = 0;
  while (i < body.size()) {
    while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    if (i == body.size()) break;
    const std::size_t a = i;
    while (i < body.size() && body[i] != '=' && !std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    const std::string key = body.substr(a, i - a);
    while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    if (key.empty() || i >= body.size() || body[i] != '=') return false;
    ++i;
    while (i < body.size() && std::isspace(static_cast<unsigned char>(body[i]))) ++i;
    if (i >= body.size() || (body[i] != '"' && body[i] != '\'')) return false;
    const char q = body[i++];
    const std::size_t end = body.find(q, i);
    if (end == std::string::npos || attrs.count(key)) return false;
    attrs[key] = xmlUnescape(body.substr(i, end - i));
    i = end + 1;
  }
  return true;
}

// A quoted attribute may itself contain '>'. Only an unquoted '>' ends the tag.
inline std::size_t xmlTagEnd(const std::string& s, std::size_t i) {
  char quote = 0;
  for (; i < s.size(); ++i) {
    const char c = s[i];
    if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '>') {
      return i;
    } else if (c == '<') {
      return std::string::npos;
    }
  }
  return std::string::npos;
}

inline bool parseXml(const std::string& s, Fields& out) {
  // Accept the common scoreboard shapes, including adjacent complete elements.
  // Never publish a prefix of an XML file caught halfway through a write.
  struct Element {
    std::string tag, name, text;
    bool child = false;
  };
  std::vector<Element> open;
  std::size_t i = 0;
  while (i < s.size()) {
    if (s[i] != '<') {
      std::size_t next = s.find('<', i);
      if (next == std::string::npos) next = s.size();
      const std::string text = s.substr(i, next - i);
      if (open.empty()) {
        if (!trim(text).empty()) return false;
      } else {
        open.back().text += xmlUnescape(text);
      }
      i = next;
      continue;
    }
    if (s.compare(i, 4, "<!--") == 0) {
      const std::size_t end = s.find("-->", i + 4);
      if (end == std::string::npos) return false;
      i = end + 3;
      continue;
    }
    if (s.compare(i, 2, "<?") == 0) {
      const std::size_t end = s.find("?>", i + 2);
      if (end == std::string::npos) return false;
      i = end + 2;
      continue;
    }
    if (s.compare(i, 9, "<![CDATA[") == 0) {
      const std::size_t end = s.find("]]>", i + 9);
      if (end == std::string::npos || open.empty()) return false;
      open.back().text += s.substr(i + 9, end - i - 9);
      i = end + 3;
      continue;
    }
    if (s.compare(i, 2, "<!") == 0) return false;   // no DTD or external entities
    const std::size_t close = xmlTagEnd(s, i + 1);
    if (close == std::string::npos) return false;
    std::string inner = trim(s.substr(i + 1, close - i - 1));
    if (inner.empty()) return false;
    i = close + 1;
    if (inner.front() == '/') {
      if (open.empty() || trim(inner.substr(1)) != open.back().tag) return false;
      const Element& element = open.back();
      if (!element.child) {
        out.set(element.name.empty() ? element.tag : element.name, trim(element.text));
      }
      open.pop_back();
      continue;
    }
    const bool selfClosing = inner.back() == '/';
    if (selfClosing) inner = trim(inner.substr(0, inner.size() - 1));
    std::size_t nameEnd = 0;
    while (nameEnd < inner.size() && !std::isspace(static_cast<unsigned char>(inner[nameEnd]))) ++nameEnd;
    const std::string tag = inner.substr(0, nameEnd);
    if (tag.empty() || tag.find_first_of("/=<>\"'") != std::string::npos) return false;
    std::map<std::string, std::string> attrs;
    if (!xmlAttributes(inner.substr(nameEnd), attrs)) return false;
    for (const auto& [k, v] : attrs) {
      if (normalizeKey(k) != "name") out.set(k, v);
    }
    if (!open.empty()) open.back().child = true;
    const auto n = attrs.find("name");
    if (selfClosing) {
      // <item name="Clock" value="12:34"/>
      if (n != attrs.end()) {
        for (const char* k : {"value", "text", "val"}) {
          if (const auto v = attrs.find(k); v != attrs.end()) { out.set(n->second, v->second); break; }
        }
      }
    } else {
      if (open.size() >= 32) return false;
      open.push_back({tag, n == attrs.end() ? std::string() : n->second, {}, false});
    }
  }
  return open.empty();
}

inline bool csvRow(const std::string& line, std::vector<std::string>& cells) {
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
  if (quoted) return false;
  cells.push_back(trim(cell));
  return true;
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
  std::vector<std::string> header;
  if (!csvRow(rows[0], header) || header.size() < 2) return false;
  int nameCol = -1, valueCol = -1;
  for (int c = 0; c < static_cast<int>(header.size()); ++c) {
    const std::string k = normalizeKey(header[static_cast<std::size_t>(c)]);
    if (k == "name" && nameCol < 0) nameCol = c;
    if ((k == "text" || k == "value") && valueCol < 0) valueCol = c;
  }
  if (nameCol >= 0 && valueCol >= 0) {
    // Name,Text,... -- one field to a row (ScoreSight).
    for (std::size_t r = 1; r < rows.size(); ++r) {
      std::vector<std::string> row;
      if (!csvRow(rows[r], row) || static_cast<int>(row.size()) <= std::max(nameCol, valueCol)) return false;
      out.set(row[static_cast<std::size_t>(nameCol)], row[static_cast<std::size_t>(valueCol)]);
    }
    return true;
  }
  // A header row and a row of values.
  std::vector<std::string> values;
  if (!csvRow(rows[1], values) || values.size() != header.size()) return false;
  for (std::size_t c = 0; c < header.size(); ++c) out.set(header[c], values[c]);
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
  if (first < text.size() && text.compare(first, 3, "\xEF\xBB\xBF") == 0) {
    first += 3;   // a byte-order mark
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
  }
  if (first >= text.size()) return out;
  const char c = text[first];
  if (c == '{' || c == '[') {
    const std::string body = text.substr(first);
    detail::Json reader {body, 0, out};
    if (!reader.value("", "")) return {};
    reader.ws();
    if (reader.i != body.size()) return {};   // no partial/concatenated snapshots on air
  } else if (c == '<') {
    if (!detail::parseXml(text.substr(first), out)) return {};
  } else {
    const auto rows = detail::lines(text);
    if (rows.size() >= 2 && rows[0].find(',') != std::string::npos && rows[0].find('=') == std::string::npos) {
      if (!detail::parseCsv(text.substr(first), out)) return {};
    } else {
      detail::parseLines(text.substr(first), out);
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
