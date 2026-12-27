// Checks core/score_feed.hpp: each shape a scoreboard feed comes in reads into
// the same fields, names match whatever they are called, and {{...}} in a
// lower third's text is filled. Run by CTest (score-feed).
#include "core/score_feed.hpp"

#include <cstdio>
#include <string>

using namespace deckboy::scorefeed;

static int failures = 0;

static void check(bool ok, const char* what, const std::string& got = {}) {
  std::printf("  %-62s %s%s\n", what, ok ? "ok" : "FAIL  ", ok ? "" : got.c_str());
  if (!ok) ++failures;
}

static std::string get(const Fields& f, const char* name) {
  std::string v = "<missing>";
  lookup(f, name, v);
  return v;
}

int main() {
  // Sportzcast-style keys (its documented MQTT JSON contract).
  {
    const auto f = parse(R"({"OriginType":"Cloud","Clock":"12:34","HomeTeamName":"HOME","GuestTeamName":"GUEST","HomeScore":"21","GuestScore":"14","Period":"2","ClockStatus":"R"})");
    check(get(f, "Clock") == "12:34", "JSON keys: Clock", get(f, "Clock"));
    check(get(f, "Home Score") == "21", "JSON keys: Home Score finds HomeScore", get(f, "Home Score"));
    check(get(f, "Away Score") == "14", "JSON keys: Away Score finds GuestScore", get(f, "Away Score"));
    check(get(f, "away team name") == "GUEST", "JSON keys: away team name finds GuestTeamName", get(f, "away team name"));
  }
  // ScoreSight's /json: an array of {name, text}.
  {
    const auto f = parse(R"([{"name":"Home Score","text":"2"},{"name":"Away Score","text":"1"},{"name":"Time","text":"0:52"}])");
    check(get(f, "home_score") == "2", "ScoreSight JSON array: Home Score", get(f, "home_score"));
    check(get(f, "Clock") == "0:52", "ScoreSight JSON array: Clock finds Time", get(f, "Clock"));
  }
  // Nested JSON.
  {
    const auto f = parse(R"({"home":{"name":"Lions","score":3},"away":{"name":"Bears","score":0},"clock":{"display":"05:00","running":true}})");
    check(get(f, "home.score") == "3", "nested JSON: home.score", get(f, "home.score"));
    check(get(f, "visitor.name") == "Bears", "nested JSON: visitor.name finds away.name", get(f, "visitor.name"));
    check(get(f, "clock.running") == "true", "nested JSON: a true", get(f, "clock.running"));
  }
  // ScoreSight's CSV.
  {
    const auto f = parse("Name,Text,State,X,Y,Width,Height\r\nTime,0:52,SameNoChange,843.6,663.0,359.1,207.1\r\nHome Score,35,SameNoChange,525.9,638.4,214.6,175.2\r\n");
    check(get(f, "Home Score") == "35", "ScoreSight CSV: Home Score", get(f, "Home Score"));
    check(get(f, "time") == "0:52", "ScoreSight CSV: Time", get(f, "time"));
  }
  // A header row and a value row.
  {
    const auto f = parse("HomeScore,AwayScore,Period,\"Clock\"\n7,3,\"1st\",\"10:00\"\n");
    check(get(f, "Period") == "1st" && get(f, "Clock") == "10:00", "CSV header and values", get(f, "Period") + " " + get(f, "Clock"));
  }
  // XML, three ways.
  {
    const auto f = parse("<?xml version=\"1.0\"?><scoreboard><HomeScore>4</HomeScore><AwayScore>2</AwayScore><Clock>11:07.3</Clock><!-- note --></scoreboard>");
    check(get(f, "Home Score") == "4" && get(f, "Clock") == "11:07.3", "XML elements", get(f, "Home Score") + " " + get(f, "Clock"));
    const auto g = parse("<data><field name=\"Home Fouls\">5</field><field name=\"Shot Clock\">14</field></data>");
    check(get(g, "Home Fouls") == "5" && get(g, "shotclock") == "14", "XML named fields", get(g, "Home Fouls"));
    const auto h = parse("<data HomeScore=\"9\" AwayScore=\"8\" Period=\"OT\"/><item name=\"Clock\" value=\"0:09\"/>");
    check(get(h, "Home Score") == "9" && get(h, "period") == "OT" && get(h, "clock") == "0:09", "XML attributes", get(h, "clock"));
    const auto e = parse("<t><Team>A &amp; B</Team></t>");
    check(get(e, "team") == "A & B", "XML entities", get(e, "team"));
  }
  // Plain lines.
  {
    const auto f = parse("Home Score = 12\nClock: 03:21\n\nPeriod=4\n");
    check(get(f, "Home Score") == "12" && get(f, "Clock") == "03:21" && get(f, "Period") == "4", "plain lines",
          get(f, "Clock"));
  }
  // Filling a lower third's words.
  {
    const auto f = parse(R"({"HomeScore":"21","GuestScore":"14","Clock":"12:34","Period":"2"})");
    const std::string title = expand("LIONS {{Home Score}} - {{Away Score}} BEARS", f);
    check(title == "LIONS 21 - 14 BEARS", "expand a title", title);
    const std::string sub = expand("Q{{period}}  {{clock}}  {{shot clock}}", f);
    check(sub == "Q2  12:34  ", "a field not sent is left empty", sub);
    check(expand("no fields here {{", f) == "no fields here {{", "an unclosed {{ is left as written");
    check(placeholders("{{A}} and {{B}}").size() == 2, "placeholders lists what a text asks for");
  }
  // Rubbish does not crash and gives nothing useful.
  {
    const auto f = parse("{\"a\": [1, 2, {\"b\": ");
    check(true, "a cut-off JSON document is read without a crash");
    (void)f;
    check(parse("").empty() && parse("   ").empty(), "an empty document has no fields");
  }
  std::printf("%s\n", failures == 0 ? "all score feed checks pass" : "SCORE FEED CHECKS FAILED");
  return failures == 0 ? 0 : 1;
}
