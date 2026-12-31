#include "engine/card_picture_check.hpp"
#include "engine/hdr_effects_check.hpp"
#include <cstring>
int main(int argc, char** argv) {
  const char* m = argc > 1 ? argv[1] : "check";
  if (!std::strcmp(m, "card")) return deckboy::cardpicture::runCheck(true, false);
  if (!std::strcmp(m, "views")) return deckboy::cardpicture::runCheck(true, true);
  if (!std::strcmp(m, "cost")) return deckboy::hdreffects::runCost(640, 360, {"flow_mosh:1:0.5:0.5:0.5:0.5", "blur:1"});
  return deckboy::hdreffects::runCheck({});
}
