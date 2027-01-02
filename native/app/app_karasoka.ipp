// SPDX-License-Identifier: GPL-3.0-or-later
// Karasoka Lumiso: a quiet card pocket and a two-player edge-capture table.
// Included inside App, after the lesson definitions.
struct KarasokaUi {
  bool open = false, loaded = false, playing = false, finished = false, master = false;
  bool lastDrop = false, starterGranted = false;
  int intro = -1, practiceVoice = 0;
  // 0 unanswered, 1 declined, 2 accepted. One invitation per profile.
  int inviteAnswer = 0, inviteStage = 0, inviteGuest = -1;
  bool inviteWrong = false;
  std::array<SDL_Rect,3> inviteButtons {};
  std::array<bool,deckboy::karasoka::cardCount> consideredThisLesson {};
  int boss = -1, matchBoss = -1, matchLevel = 0, completedLessons = 0;
  int tab = 0, page = 0, selected = -1, cursor = 0, reveal = -1, pocketCursor = 0, rulePage = 0;
  bool pocketKeyboard = false;
  int sealTaps = 0;
  Uint64 revealAt = 0, aiAt = 0, peekAt = 0;
  int peek = -1;
  bool soundPending = false;
  int soundCard = 0;
  int actionCard=-1;
  Uint64 actionAt=0;
  bool actionCapture=false;
  std::vector<Uint8> sound;
  std::array<bool,9> secrets {};
  std::array<bool,deckboy::karasoka::cardCount> seen {}, owned {}, earned {}, bossUnlocked {};
  std::array<int,deckboy::karasoka::cardCount> attempts {};
  std::array<bool,3> endGates {}, endWins {};
  std::array<int,5> deck {{0,1,2,3,4}};
  deckboy::karasoka::Board board;
  struct Hit { SDL_Rect rect; int action; int value; };
  std::vector<Hit> hits;
  // Render-target faces are cached per renderer, theme and UI scale.
  SDL_Renderer* faceRenderer = nullptr;
  std::array<SDL_Texture*,deckboy::karasoka::cardCount> faceTextures {};
  std::array<SDL_Texture*,deckboy::karasoka::cardCount> artTextures {};
  std::array<SDL_Texture*,9> tileTextures {};
  std::uint64_t faceSignature = 0;
};
KarasokaUi karasoka_;
fs::path karasokaFile() const { return Paths::stateDir() / "karasoka.txt"; }

void saveKarasoka() {
  std::error_code ec;
  fs::create_directories(Paths::stateDir(), ec);
  std::ostringstream out;
  out << "version 3\n";
  out << "starter " << int(karasoka_.starterGranted) << '\n';
  out << "invitation " << karasoka_.inviteAnswer << '\n';
  for(int i=0;i<3;++i) {
    if(karasoka_.endGates[i]) out << "gate " << i << '\n';
    if(karasoka_.endWins[i]) out << "victory " << i << '\n';
  }
  for (int s=1;s<=8;++s) if (karasoka_.secrets[s]) out << "secret " << s << '\n';
  for (int i=0;i<deckboy::karasoka::cardCount;++i) if (karasoka_.seen[i]) out << "seen " << i << '\n';
  for (int i=0;i<deckboy::karasoka::cardCount;++i) {
    if (karasoka_.earned[i]) out << "earned " << i << '\n';
    if (karasoka_.attempts[i]>0) out << "tries_" << i << ' ' << karasoka_.attempts[i] << '\n';
  }
  for (int id : karasoka_.deck) out << "deck " << id << '\n';
  if (!deckboy::core::replaceFileAtomically(karasokaFile(),out.str()))
    triggerToastTranslated(deckboy::core::i18n::format("could not write to {1}",{"Card Pocket"}),ToastKind::Warning,kToastReadableMs);
}
void refreshKarasoka() {
  const LessonsProgress p = readLessonsProgress();
  const bool allGlasses = rakiaGlassesComplete(p);
  if (allGlasses) karasoka_.secrets[2] = true;
  // Recover discoveries made before Card Pocket existed.
  if (project_.sealB.size()==64) karasoka_.secrets[5]=true;
  if (project_.sealT.size()==64) karasoka_.secrets[6]=true;
  if (project_.sealM.size()==64) karasoka_.secrets[7]=true;
  std::error_code ec;
  if (fs::exists(Paths::stateDir()/"found-sources",ec)) karasoka_.secrets[8]=true;
  ec.clear();
  if (fs::is_directory(Paths::stateDir()/"sealed",ec)) {
    for (fs::directory_iterator it(Paths::stateDir()/"sealed",ec), end; !ec && it!=end; it.increment(ec)) {
      if (toLower(it->path().extension().string())==".jpg") { karasoka_.secrets[4]=true; break; }
    }
  }
  karasoka_.completedLessons=static_cast<int>(p.done.size());
  for (int i=0;i<deckboy::karasoka::cardCount;++i) {
    const auto& c=deckboy::karasoka::cards[i];
    karasoka_.bossUnlocked[i]=deckboy::karasoka::isLessonGuest(i) && p.done.count(c.lesson)>0;
    karasoka_.owned[i] = c.secret ? karasoka_.secrets[c.secret] :
      (deckboy::karasoka::endTier(i)>=0 ? karasoka_.earned[i] :
       (!*c.lesson ? karasoka_.starterGranted : karasoka_.earned[i]));
  }
  constexpr int base=deckboy::karasoka::baseCardCount;
  const bool complete=std::all_of(karasoka_.owned.begin(),karasoka_.owned.begin()+base,[](bool b){return b;});
  karasoka_.bossUnlocked[base]=complete;
  karasoka_.bossUnlocked[base+1]=karasoka_.endGates[1] && karasoka_.endWins[0];
  karasoka_.bossUnlocked[base+2]=karasoka_.endGates[2] && karasoka_.endWins[1];
  if(karasoka_.boss<0 || !karasoka_.bossUnlocked[karasoka_.boss]) {
    karasoka_.boss=-1;
    for(int i=0;i<deckboy::karasoka::cardCount;++i)
      if(karasoka_.bossUnlocked[i]) { karasoka_.boss=i; break; }
  }
}
void cycleKarasokaBoss(int direction) {
  constexpr int n=deckboy::karasoka::cardCount;
  int start=karasoka_.boss<0 ? (direction>0 ? n-1 : 0) : karasoka_.boss;
  for(int step=1;step<=n;++step) {
    int i=(start+direction*step+n*2)%n;
    if(karasoka_.bossUnlocked[i]) { karasoka_.boss=i; return; }
  }
}
void loadKarasoka() {
  if (karasoka_.loaded) return;
  karasoka_.loaded = true;
  // Starter cards are revealed when a guest gives them to the player.
  std::ifstream in(karasokaFile());
  std::string key;
  int value=0, slot=0, version=0;
  while (in >> key >> value) {
    if (key=="version") version=value;
    if (key=="starter") karasoka_.starterGranted=value==1;
    if (key=="gate" && value>=1 && value<=2) karasoka_.endGates[value]=true;
    if (key=="victory" && value>=0 && value<3) karasoka_.endWins[value]=true;
    if (key=="invitation" && value>=0 && value<=2) karasoka_.inviteAnswer=value;
    if (key=="earned" && value>=0 && value<deckboy::karasoka::cardCount) karasoka_.earned[value]=true;
    if (key.rfind("tries_",0)==0) {
      const char* begin=key.c_str()+6; char* end=nullptr; long id=std::strtol(begin,&end,10);
      if(end!=begin && *end=='\0' && id>=0 && id<deckboy::karasoka::cardCount && value>0)
        karasoka_.attempts[static_cast<int>(id)]=std::min(value,1000000000);
    }
    if (key=="secret" && value>=1 && value<=8) karasoka_.secrets[value]=true;
    if (key=="seen" && value>=0 && value<deckboy::karasoka::cardCount) karasoka_.seen[value]=true;
    if (key=="deck" && slot<5) karasoka_.deck[slot++]=value;
  }
  // Preserve cards granted automatically by version 1. New profiles earn
  // lesson cards only from a successful boss drop.
  if(version==1 || version==2) {
    karasoka_.starterGranted=true;
    for(int i=0;i<5;++i) karasoka_.seen[i]=true;
  }
  if(version==1) {
    const auto progress=readLessonsProgress();
    for(int i=0;i<deckboy::karasoka::cardCount;++i) {
      const auto& c=deckboy::karasoka::cards[i];
      if(*c.lesson && progress.done.count(c.lesson)>0) karasoka_.earned[i]=true;
    }
  }
  refreshKarasoka();
  if(version==1 || version==2) saveKarasoka();
  std::array<bool,deckboy::karasoka::cardCount> used {};
  bool valid=true;
  for (int id : karasoka_.deck) {
    if (id<0 || id>=deckboy::karasoka::cardCount || !karasoka_.owned[id] || used[id]) { valid=false; break; }
    used[id]=true;
  }
  if (!valid) karasoka_.deck={{0,1,2,3,4}};
}
void karasokaCodeSignal(std::string_view expression) {
  const int gate=deckboy::karasoka::cadenceSignal(expression);
  if(!gate) return;
  loadKarasoka();
  if(!karasoka_.endWins[gate-1] || karasoka_.endGates[gate]) return;
  karasoka_.endGates[gate]=true; refreshKarasoka(); saveKarasoka();
  triggerToastTranslated(lessonText("A signal answered."),ToastKind::Help,kToastReadableMs);
}
int visibleKarasokaCount() const {
  int n=deckboy::karasoka::baseCardCount;
  for(int i=n;i<deckboy::karasoka::cardCount;++i) if(karasoka_.owned[i]) ++n;
  return n;
}
int visibleKarasokaId(int n) const {
  constexpr int base=deckboy::karasoka::baseCardCount;
  if(n>=0 && n<base) return n;
  int pos=base;
  for(int i=base;i<deckboy::karasoka::cardCount;++i)
    if(karasoka_.owned[i] && pos++==n) return i;
  return -1;
}
// Short, quiet bell signatures: each card has a stable pitch and rhythm.
// The wave channel gives the chime a round attack; the pulse is a tiny sparkle.
void karasokaCardSound(int id,bool reveal=false,bool capture=false) {
  if (!project_.uiSoundsEnabled || !uiAudioStream_ || id<0 || id>=deckboy::karasoka::cardCount) return;
  if (SDL_GetTicks()<uiJingleUntilMs_) {
    if(reveal) { karasoka_.soundPending=true; karasoka_.soundCard=id; }
    return;
  }
  queueDmgPattern(deckboy::karasoka::cardSound(id,reveal,capture),reveal?0.075f:0.055f);
}
void karasokaJingle(bool victory=false) {
  if (!project_.uiSoundsEnabled || !uiAudioStream_ || SDL_GetTicks()<uiJingleUntilMs_) return;
  queueDmgPattern(deckboy::karasoka::titleJingle(victory),0.075f);
  uiJingleUntilMs_=SDL_GetTicks()+(victory?570:1550);
}
void karasokaRevealSound(int id) { karasokaCardSound(id,true); }
void karasokaPeek(int id) {
  if (karasoka_.inviteAnswer != 2) return;
  karasoka_.peek=id; karasoka_.peekAt=0;
}

void karasokaCheckAwards() {
  loadKarasoka();
  // Keep discoveries quiet until the guest's invitation is accepted.
  if (karasoka_.inviteAnswer != 2) { refreshKarasoka(); saveKarasoka(); return; }
  const auto before=karasoka_.owned;
  const auto previousBosses=karasoka_.bossUnlocked;
  refreshKarasoka();
  for(int i=0;i<deckboy::karasoka::cardCount;++i)
    if(karasoka_.bossUnlocked[i] && !previousBosses[i]) {
      triggerToast(deckboy::core::i18n::format("Boss unlocked: {1}",{deckboy::karasoka::cards[i].name}),ToastKind::Help,kToastReadableMs);
      break;
    }
  int newCard=-1;
  for (int i=0;i<deckboy::karasoka::cardCount;++i)
    if (karasoka_.owned[i] && !before[i] && newCard<0) newCard=i;
  if (newCard>=0) {
    karasokaPeek(newCard);
    saveKarasoka();
    karasokaRevealSound(newCard);
    triggerToast("New card in Card Pocket", ToastKind::Help, kToastReadableMs);
  }
}
void karasokaSecret(int secret) {
  loadKarasoka();
  if (secret<1 || secret>8 || karasoka_.secrets[secret]) return;
  karasoka_.secrets[secret]=true;
  refreshKarasoka();
  if (karasoka_.inviteAnswer != 2) { saveKarasoka(); return; }
  int card=-1;
  for(int i=0;i<deckboy::karasoka::cardCount;++i)
    if(deckboy::karasoka::cards[i].secret==secret) { card=i; karasokaPeek(i); break; }
  saveKarasoka();
  karasokaRevealSound(card);
  triggerToast("New card in Card Pocket", ToastKind::Help, kToastReadableMs);
}
bool karasokaComplete() const {
  return std::all_of(karasoka_.owned.begin(),karasoka_.owned.begin()+deckboy::karasoka::baseCardCount,[](bool b){return b;});
}
void karasokaNextReveal() {
  if (karasoka_.reveal>=0) {
    karasoka_.seen[karasoka_.reveal]=true;
    saveKarasoka();
  }
  karasoka_.reveal=-1;
  for (int i=0;i<deckboy::karasoka::cardCount;++i) {
    if (karasoka_.owned[i] && !karasoka_.seen[i]) {
      karasoka_.reveal=i;
      karasoka_.revealAt=SDL_GetTicks();
      karasokaRevealSound(i);
      break;
    }
  }
}
void openKarasoka() {
  if (tutorial_.active || bugSwat_.active) return;
  loadKarasoka();
  if (karasoka_.inviteAnswer != 2 || !karasoka_.starterGranted) return;
  refreshKarasoka();
  saveKarasoka();
  lessonsListOpen_=false;
  karasoka_.open=true;
  karasoka_.peek=-1;
  karasoka_.tab=0;
  karasoka_.selected=-1;
  karasoka_.page=0;
  karasoka_.pocketCursor=0;
  karasoka_.pocketKeyboard=false;
  karasoka_.playing=false;
  karasoka_.finished=false;
  playUiSound(UiSoundEffect::Navigate);
  karasokaNextReveal();
}
void closeKarasoka() {
  if (karasoka_.reveal>=0) {
    // Leave this card unseen if the operator exits before acknowledging it.
    karasoka_.reveal=-1;
  }
  karasoka_.open=false;
  karasoka_.playing=false;
  karasoka_.finished=false;
  lessonsListOpen_=true;
  playUiSound(UiSoundEffect::Navigate);
}
void startKarasoka(bool master=false,int boss=-1) {
  if(!karasoka_.starterGranted) return;
  if(boss>=0 && (boss>=deckboy::karasoka::cardCount || !karasoka_.bossUnlocked[boss])) return;
  karasoka_.master=master && karasokaComplete();
  karasoka_.matchBoss=boss;
  karasoka_.matchLevel=boss>=0 ? deckboy::karasoka::bossLevel(boss,karasoka_.completedLessons) : 0;
  karasoka_.lastDrop=false;
  karasoka_.intro=boss>=0 ? boss : (karasoka_.practiceVoice++%5);
  if(boss>=0) karasoka_.board.start(karasoka_.deck,deckboy::karasoka::bossDeck(boss));
  else karasoka_.board.start(karasoka_.deck);
  karasoka_.selected=-1;
  karasoka_.cursor=4;
  karasoka_.playing=true;
  karasoka_.finished=false;
  karasoka_.aiAt=0; karasoka_.actionCard=-1;
  karasokaJingle();
}
void serviceKarasoka() {
  if (karasoka_.soundPending && SDL_GetTicks()>=uiJingleUntilMs_) {
    karasoka_.soundPending=false;
    if(karasoka_.reveal==karasoka_.soundCard) karasoka_.revealAt=SDL_GetTicks();
    if(karasoka_.peek==karasoka_.soundCard) karasoka_.peekAt=SDL_GetTicks();
    karasokaRevealSound(karasoka_.soundCard);
  }
  if (!karasoka_.open || !karasoka_.playing || karasoka_.finished || karasoka_.intro>=0) return;
  auto& b=karasoka_.board;
  if (b.moves>=9) {
    karasoka_.finished=true;
    if (b.score(1)>b.score(2)) {
      const int boss=karasoka_.matchBoss;
      const int tier=deckboy::karasoka::endTier(boss);
      if(tier>=0) { karasoka_.endWins[tier]=true; saveKarasoka(); }
      if(boss>=0 && !karasoka_.owned[boss]) {
        auto& tries=karasoka_.attempts[boss];
        if(tries<1000000000) ++tries;
        if(deckboy::karasoka::cardDrop(boss,tries,karasoka_.matchLevel)) {
          karasoka_.earned[boss]=true;
          karasoka_.lastDrop=true;
          refreshKarasoka();
        }
        saveKarasoka();
      }
      karasokaSecret(3);
      if(karasoka_.peek<0 && karasoka_.reveal<0) karasokaJingle(true);
    }
    return;
  }
  if (b.turn==2 && SDL_GetTicks()>=karasoka_.aiAt) {
    const auto move=b.bestBossMove(karasoka_.matchBoss>=0 ? karasoka_.matchLevel : (karasoka_.master ? 3 : 1));
    const int id=move.slot>=0 ? b.hands[1][move.slot] : -1, before=b.score(2);
    if(b.play(move)) {
      karasoka_.actionCard=id; karasoka_.actionAt=SDL_GetTicks();
      karasoka_.actionCapture=b.score(2)>before+1;
      karasokaCardSound(id,false,karasoka_.actionCapture);
    }
  }
}
void karasokaPlayAt(int square) {
  if (!karasoka_.playing || karasoka_.finished || karasoka_.board.turn!=1) return;
  const int slot=karasoka_.selected;
  const int id=slot>=0 && slot<5 ? karasoka_.board.hands[0][slot] : -1;
  const int before=karasoka_.board.score(1);
  if (karasoka_.board.play({slot,square})) {
    karasoka_.actionCard=id; karasoka_.actionAt=SDL_GetTicks();
    karasoka_.actionCapture=karasoka_.board.score(1)>before+1;
    karasokaCardSound(id,false,karasoka_.actionCapture);
    karasoka_.selected=-1;
    karasoka_.aiAt=SDL_GetTicks()+380;
  }
}
void karasokaToggleDeck(int id) {
  if (id<0 || id>=deckboy::karasoka::cardCount || !karasoka_.owned[id]) return;
  // A deck always has five distinct cards. Select a replacement slot first.
  auto it=std::find(karasoka_.deck.begin(),karasoka_.deck.end(),id);
  if (it!=karasoka_.deck.end()) {
    karasoka_.selected=static_cast<int>(it-karasoka_.deck.begin());
  } else if (karasoka_.selected>=0 && karasoka_.selected<5) {
    karasoka_.deck[karasoka_.selected]=id;
    karasoka_.selected=-1;
    saveKarasoka();
    playUiSound(UiSoundEffect::Toggle);
  } else {
    triggerToast("Select a deck slot first", ToastKind::Help);
  }
}
void karasokaHit(SDL_Rect r,int action,int value=0) {
  if (r.w>0 && r.h>0) karasoka_.hits.push_back({r,action,value});
}
void karasokaButton(SDL_Rect r,const std::string& label,int action,int value=0,bool active=false) {
  Primitives::drawFramedPanel(controlRenderer_,r,active?pal.light:pal.tile,pal.deep,pal.mid);
  drawCenteredTextSafe(controlRenderer_,fontSmall_,r,lessonText(label),active?pal.deep:pal.fg);
  karasokaHit(r,action,value);
}
// Load only packaged, offline art; renderer-owned textures are released on reset.
SDL_Texture* karasokaArtTexture(int id,bool tile=false) {
  if(!controlRenderer_ || id<0 || id>=(tile ? 9 : deckboy::karasoka::cardCount)) return nullptr;
  if(karasoka_.faceRenderer && karasoka_.faceRenderer!=controlRenderer_) return nullptr;
  SDL_Texture*& tex=tile ? karasoka_.tileTextures[id] : karasoka_.artTextures[id];
  if(tex) return tex;
  char name[16] {}; std::snprintf(name,sizeof(name),"%02d.png",id);
  const auto file=Paths::dataDir()/"karasoka"/(tile ? "table" : "portraits")/name;
  SDL_Surface* surface=SDL_LoadSurface(file.string().c_str());
  if(!surface) return nullptr;
  tex=SDL_CreateTextureFromSurface(controlRenderer_,surface);
  SDL_DestroySurface(surface);
  if(tex) {
    karasoka_.faceRenderer=controlRenderer_;
    SDL_SetTextureBlendMode(tex,SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex,SDL_SCALEMODE_LINEAR);
  }
  return tex;
}
// Each face has its own portrait. Abstract concepts get an original little
// instrument face; the teachers and lesson guests reuse their existing art.
void drawKarasokaFace(SDL_Rect r,int id) {
  if(SDL_Texture* art=karasokaArtTexture(id)) {
    const SDL_FRect dst{float(r.x),float(r.y),float(r.w),float(r.h)};
    if(SDL_RenderTexture(controlRenderer_,art,nullptr,&dst)) return;
  }
  const char* portrait=deckboy::karasoka::cards[id].portrait;
  if (std::string_view(portrait)=="@pixel" || std::string_view(portrait)=="@prof") {
    drawTutorialPortrait(r,std::string_view(portrait)=="@pixel",false);
  } else if (std::string_view(portrait)=="@rat") {
    Primitives::fillRect(controlRenderer_,r,pal.dark);
    const int k=std::max(1,std::min(r.w/kRatDadW,r.h/kRatDadH));
    drawRatDadSprite(controlRenderer_,r.x+(r.w-kRatDadW*k)/2,r.y+(r.h-kRatDadH*k)/2,k,false,false);
  } else if (std::string_view(portrait).rfind("@deck",0)==0) {
    Primitives::fillRect(controlRenderer_,r,pal.dark);
    deckboy::face::Pokes pokes {};
    const auto face=deckboy::face::layout({r.x,r.y,r.w,r.h},animationNow_,deckboy::face::Mood {},pokes,18,64,faceStyle());
    const int tier=deckboy::karasoka::endTier(id);
    const SDL_Color ink=tier==1 ? SDL_Color{170,219,255,255} :
                        tier==2 ? SDL_Color{182,181,241,255} : pal.light;
    if (!face.gone) for (const auto& box:face.solid) {
      Primitives::fillRect(controlRenderer_,{box.x,box.y,box.w,box.h},ink);
    }
    if(tier>0) {
      const int z=std::max(1,r.w/18);
      Primitives::fillRect(controlRenderer_,{r.x+r.w/3,r.y+z,r.w/3,z},ink);
      if(tier==2) for(int j=0;j<3;++j)
        Primitives::fillRect(controlRenderer_,{r.x+(j+1)*r.w/4,r.y+2*z,z,z},ink);
    }
  } else if (*portrait!='@' && drawGuestPortrait(r,portrait,false)) {
    return;
  } else {
    Primitives::fillRect(controlRenderer_,r,pal.dark);
    // Tiny personified instruments: frame, mixer, pointer, wisp, keeper,
    // spectre, plinth, vat, reader and moth. Each has a different silhouette.
    static constexpr const char* glyphs[][10] = {
      {"..........","..######..",".##....##.",".#......#.",".#.o..o.#.",".#..vv..#.",".#......#.",".##....##.","..######..",".........."},
      {"...#..#...","..######..",".########.",".#o.##.o#.",".########.",".#.|vv|.#.",".#..##..#.",".########.","..#....#..",".........."},
      {"....##....","...####...","..######..",".###oo###.",".###vv###.","..######..","...####...","..##..##..",".##....##.",".........."},
      {".....#....","....##....","...####...","..######..",".##o..o##.",".###vv###.","..######..","...####...","....##....",".........."},
      {"..#....#..","..######..",".########.",".#o....o#.",".#..vv..#.",".########.","..######..","..##..##..",".###..###.",".........."},
      {"...####...","..######..",".########.",".##o..o##.",".###vv###.","..######..","..######..","...#..#...","..#....#..",".........."},
      {"..........","...####...","..######..",".########.",".#o....o#.",".#..vv..#.","..######..","...####...","..######..",".........."},
      {"...####...","....##....","..######..",".########.",".#o....o#.",".#..vv..#.","..######..","..######..",".########.",".........."},
      {"..######..",".########.",".#o....o#.",".#..vv..#.",".########.","..######..","..######..",".###..###.",".##....##.",".........."},
      {"..#....#..","...#..#...","..######..",".########.",".#o....o#.",".#..vv..#.","..######..",".###..###.","##......##",".........."},
      {"...####...","....##....","....##....","...####...","..######..",".########.",".#o....o#.",".#..vv..#.",".########.","..######.."}
    };
    int variant=0;
    switch(id) {
      case 4: variant=9; break; case 23: variant=1; break;
      case 25: variant=2; break; case 33: variant=3; break;
      case 35: variant=4; break; case 36: variant=5; break;
      case 37: variant=6; break; case 38: variant=7; break;
      case 39: variant=8; break; case 34: variant=10; break; default: variant=9; break;
    }
    const int u=std::max(1,std::min(r.w/10,r.h/10));
    const int ox=r.x+(r.w-10*u)/2, oy=r.y+(r.h-10*u)/2;
    for(int row=0;row<10;++row) for(int col=0;col<10;++col) {
      const char c=glyphs[variant][row][col];
      if(c=='.') continue;
      const SDL_Color ink=(c=='o'||c=='v')?pal.deep:pal.light;
      Primitives::fillRect(controlRenderer_,{ox+col*u,oy+row*u,u,u},ink);
    }
  }
}
// Tiny, bounded foil sprites stay inside the portrait, never across the pips.
void drawKarasokaMotif(SDL_Rect art,int id) {
  if(art.w<12 || art.h<12) return;
  const auto cue=deckboy::karasoka::cardCue(id);
  const double time=double(animationNow_%60000u)*0.001;
  const double phase=time*(1.1+0.09*cue.rhythm)+id*0.73;
  const int unit=std::max(1,std::min(art.w,art.h)/55);
  SDL_Color ink=cue.motion==0 ? SDL_Color{255,210,139,125} :
                cue.motion==1 ? SDL_Color{128,225,255,125} :
                cue.motion==2 ? SDL_Color{232,162,255,125} : SDL_Color{150,255,198,125};
  SDL_BlendMode old=SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(controlRenderer_,&old);
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_BLEND);
  // The foil is a small GPU-rendered surface, not a sticker over the text.
  // Its slow spectral highlight stays inside the art and never alters the
  // card's silhouette or the legibility of its edge values.
  constexpr int cols=8, rows=6;
  std::array<SDL_Vertex,(cols+1)*(rows+1)> vertices {};
  std::array<int,cols*rows*6> indices {};
  const double sweep=0.55+0.76*std::sin(time*0.68+id*0.41);
  for(int y=0;y<=rows;++y) for(int x=0;x<=cols;++x) {
    const double u=double(x)/cols, v=double(y)/rows;
    const double d=u+0.36*v-sweep;
    const double gleam=std::exp(-28.0*d*d);
    const double hue=5.0*(u+0.55*v)+time*0.40+id*0.57;
    const float red=float(0.56+0.42*std::sin(hue));
    const float green=float(0.56+0.42*std::sin(hue+2.0943951));
    const float blue=float(0.56+0.42*std::sin(hue+4.1887902));
    vertices[y*(cols+1)+x]={{float(art.x)+float(u*(art.w-1)),float(art.y)+float(v*(art.h-1))},
                           {red,green,blue,float(0.025+0.19*gleam)},{0,0}};
  }
  int at=0;
  for(int y=0;y<rows;++y) for(int x=0;x<cols;++x) {
    const int a=y*(cols+1)+x, b=a+1, c=a+cols+1, d=c+1;
    for(int k:std::array<int,6>{{a,b,d,a,d,c}}) indices[at++]=k;
  }
  SDL_RenderGeometry(controlRenderer_,nullptr,vertices.data(),int(vertices.size()),indices.data(),int(indices.size()));
  for(int n=0;n<3;++n) {
    const double a=phase+n*2.0943951024;
    double x=0.5,y=0.5;
    switch(cue.motion) {
      case 0: x=0.5+0.42*std::cos(a); y=0.5+0.40*std::sin(a); break;
      case 1: x=0.5+0.40*std::sin(a*1.7); y=0.5+0.40*std::sin(a); break;
      case 2: x=0.5+0.40*std::sin(a); y=0.5+0.40*std::sin(a*2.0); break;
      default: x=0.5+0.40*std::cos(a); y=0.5+0.38*std::sin(a*0.5); break;
    }
    const int px=art.x+int(x*(art.w-1)), py=art.y+int(y*(art.h-1));
    const int k=unit*(1+int((std::sin(a*2.0)+1.0)*0.75));
    Primitives::fillRect(controlRenderer_,{px-k,py,k*3,k},ink);
    Primitives::fillRect(controlRenderer_,{px,py-k,k,k*3},ink);
  }
  SDL_SetRenderDrawBlendMode(controlRenderer_,old);
}
void drawKarasokaCardFlat(SDL_Rect r,int id,int owner,bool selected,bool locked=false) {
  const auto fitted=deckboy::karasoka::fitCardRect(r.x,r.y,r.w,r.h);
  r={fitted.x,fitted.y,fitted.w,fitted.h};
  if (id<0 || id>=deckboy::karasoka::cardCount || r.w<uiScaled(24) || r.h<uiScaled(42)) return;
  // Cards are enamel objects, not theme-coloured interface panels.
  const SDL_Color ink{24,12,39,255}, gold{234,177,102,255}, ivory{255,235,200,255};
  const SDL_Color rim=selected ? SDL_Color{142,231,234,255} : gold;
  Primitives::drawFramedPanel(controlRenderer_,r,ink,ink,rim);
  const int inset=std::max(2,r.w/36);
  for(int y=inset;y<r.h-inset;++y) {
    const float v=float(y)/float(std::max(1,r.h-1));
    const SDL_Color enamel{Uint8(78-34*v),Uint8(41-20*v),Uint8(100-35*v),255};
    Primitives::fillRect(controlRenderer_,{r.x+inset,r.y+y,r.w-2*inset,1},enamel);
  }
  const int pad=std::max(uiScaled(3),std::min(r.w,r.h)/22);
  const int edge=std::max(uiScaled(18),std::min(r.w,r.h)/7);
  const int nameH=std::max(textLineHeight(fontSmall_),uiScaled(18));
  SDL_Rect art {r.x+edge,r.y+edge,r.w-2*edge,r.h-2*edge-nameH};
  if (art.w>0 && art.h>0) {
    if (locked) {
      Primitives::fillRect(controlRenderer_,art,pal.dark);
      drawCenteredTextSafe(controlRenderer_,fontBase_,art,"?",pal.fgSoft);
    } else {
      drawKarasokaFace(art,id);
    }
  }
  const SDL_Rect pip[4]={{r.x+(r.w-edge)/2,r.y+pad/2,edge,edge},
                         {r.x+r.w-edge-pad/2,r.y+(r.h-nameH)/2-edge/2,edge,edge},
                         {r.x+(r.w-edge)/2,r.y+r.h-nameH-edge-pad/2,edge,edge},
                         {r.x+pad/2,r.y+(r.h-nameH)/2-edge/2,edge,edge}};
  if(!locked) {
    const int z=std::max(uiScaled(14),edge);
    SDL_Rect badge{r.x+pad,r.y+pad,z,z};
    Primitives::fillRect(controlRenderer_,badge,ink);
    drawCenteredTextSafe(controlRenderer_,fontSmall_,badge,
      deckboy::karasoka::styleGlyph(deckboy::karasoka::style(id)),ivory);
    const auto e=deckboy::karasoka::edges(id);
    for(int d=0;d<4;++d) {
      Primitives::drawFramedPanel(controlRenderer_,pip[d],ink,ink,gold);
      drawCenteredTextSafe(controlRenderer_,fontSmall_,pip[d],std::to_string(e[d]),ivory);
    }
  }
  drawCenteredTextSafe(controlRenderer_,fontSmall_,{r.x+pad,r.y+r.h-nameH-pad/2,r.w-2*pad,nameH},
                       locked?"Undiscovered":deckboy::karasoka::cards[id].name,
                       ivory,locked);
  if(owner>0) {
    const int mark=std::max(uiScaled(4),pad);
    Primitives::fillRect(controlRenderer_,{r.x+pad,r.y+pad,mark,mark},owner==1?rim:gold);
  }
  if(selected) {
    const int line=std::max(1,uiScaled(2));
    Primitives::fillRect(controlRenderer_,{r.x,r.y,r.w,line},rim);
    Primitives::fillRect(controlRenderer_,{r.x,r.y+r.h-line,r.w,line},rim);
  }
}
void clearKarasokaTextures() {
  for(SDL_Texture*& t:karasoka_.artTextures) { if(t) SDL_DestroyTexture(t); t=nullptr; }
  for(SDL_Texture*& t:karasoka_.tileTextures) { if(t) SDL_DestroyTexture(t); t=nullptr; }
  for(SDL_Texture*& t:karasoka_.faceTextures) {
    if(t) SDL_DestroyTexture(t);
    t=nullptr;
  }
  karasoka_.faceRenderer=nullptr; karasoka_.faceSignature=0;
}
SDL_Texture* karasokaFaceTexture(int id) {
  const int unit=std::max(48,uiScaled(64));
  std::uint64_t sig=std::uint64_t(unit);
  for(SDL_Color c:std::array<SDL_Color,8>{{pal.dark,pal.deep,pal.tile,pal.light,
                                           pal.mid,pal.fg,pal.fgSoft,pal.shellInner}}) {
    const std::uint64_t rgba=std::uint64_t(c.r) | (std::uint64_t(c.g)<<8) |
                            (std::uint64_t(c.b)<<16) | (std::uint64_t(c.a)<<24);
    sig=(sig^rgba)*1099511628211ull;
  }
  sig^=std::uint64_t(reinterpret_cast<std::uintptr_t>(fontSmall_));
  sig^=std::uint64_t(textLineHeight(fontSmall_))<<32;
  if(karasoka_.faceRenderer!=controlRenderer_ || karasoka_.faceSignature!=sig) {
    clearKarasokaTextures();
    karasoka_.faceRenderer=controlRenderer_; karasoka_.faceSignature=sig;
  }
  auto& face=karasoka_.faceTextures[id];
  if(face) return face;
  SDL_Texture* tex=deckboyCreateTexture(controlRenderer_,SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_TARGET,3*unit,4*unit);
  if(!tex) return nullptr;
  SDL_Texture* previous=SDL_GetRenderTarget(controlRenderer_);
  SDL_BlendMode blend=SDL_BLENDMODE_NONE; SDL_GetRenderDrawBlendMode(controlRenderer_,&blend);
  Uint8 cr=0,cg=0,cb=0,ca=0; SDL_GetRenderDrawColor(controlRenderer_,&cr,&cg,&cb,&ca);
  if(!SDL_SetRenderTarget(controlRenderer_,tex)) { SDL_DestroyTexture(tex); return nullptr; }
  SDL_SetRenderDrawColor(controlRenderer_,0,0,0,0); SDL_RenderClear(controlRenderer_);
  drawKarasokaCardFlat({0,0,3*unit,4*unit},id,0,false);
  SDL_SetRenderTarget(controlRenderer_,previous);
  SDL_SetRenderDrawColor(controlRenderer_,cr,cg,cb,ca);
  SDL_SetRenderDrawBlendMode(controlRenderer_,blend);
  SDL_SetTextureBlendMode(tex,SDL_BLENDMODE_BLEND);
  SDL_SetTextureScaleMode(tex,SDL_SCALEMODE_LINEAR);
  face=tex;
  return face;
}
void drawKarasokaCard(SDL_Rect r,int id,int owner,bool selected,bool locked=false) {
  const auto fit=deckboy::karasoka::fitCardRect(r.x,r.y,r.w,r.h);
  r={fit.x,fit.y,fit.w,fit.h};
  if(id<0 || id>=deckboy::karasoka::cardCount || r.w<uiScaled(24) || r.h<uiScaled(42)) return;
  // Locked cards remain plain and never populate a face texture.
  if(locked) { drawKarasokaCardFlat(r,id,owner,selected,true); return; }
  SDL_Texture* face=karasokaFaceTexture(id);
  if(!face) { drawKarasokaCardFlat(r,id,owner,selected); return; }
  constexpr int cols=12, rows=16;
  constexpr int count=(cols+1)*(rows+1);
  std::array<SDL_Vertex,count> mesh {}, layer {};
  std::array<int,cols*rows*6> idx {};
  const double t=double(animationNow_)*0.001;
  deckboy::karasoka::CardMotion motion {};
  const Uint64 now=SDL_GetTicks();
  if(karasoka_.reveal==id && now>=karasoka_.revealAt)
    motion=deckboy::karasoka::cardMotionAt(id,float(now-karasoka_.revealAt),true,false);
  else if(karasoka_.peek==id && karasoka_.peekAt && now>=karasoka_.peekAt)
    motion=deckboy::karasoka::cardMotionAt(id,float(now-karasoka_.peekAt),true,false);
  else if(karasoka_.playing && karasoka_.actionCard==id && now>=karasoka_.actionAt)
    motion=deckboy::karasoka::cardMotionAt(id,float(now-karasoka_.actionAt),false,karasoka_.actionCapture);
  float mx=0,my=0;
  SDL_GetMouseState(&mx,&my);
  const bool hover=mx>=r.x && my>=r.y && mx<r.x+r.w && my<r.y+r.h;
  const float ax=std::clamp(float(0.16*std::sin(t*0.72+id*0.61))+
    (hover ? 0.35f*(my-float(r.y))/float(r.h)-0.175f : 0.0f)+motion.tiltX,-0.6f,0.6f);
  const float ay=std::clamp(float(0.19*std::cos(t*0.61+id*0.43))+
    (hover ? 0.50f*(mx-float(r.x))/float(r.w)-0.25f : selected ? -0.10f : 0.0f)+motion.tiltY,-0.6f,0.6f);
  for(int y=0;y<=rows;++y) for(int x=0;x<=cols;++x) {
    const float u=float(x)/cols,v=float(y)/rows;
    const auto p=deckboy::karasoka::projectCard(float(r.w),float(r.h),u,v,ax,ay);
    const int i=y*(cols+1)+x;
    mesh[i]={{float(r.x)+p.x,float(r.y)+p.y},{1,1,1,1},{u,v}};
    const double d=double(u)+0.36*double(v)-(0.55+0.76*std::sin(t*0.68+id*0.41));
    const float glow=float(std::exp(-28.0*d*d));
    const double hue=5.0*(u+0.55*v)+t*0.40+id*0.57;
    const float mask=(x==0 || x==cols || y==0 || y==rows) ? 0.0f : 1.0f;
    layer[i]=mesh[i];
    layer[i].color={float(0.56+0.42*std::sin(hue)),float(0.56+0.42*std::sin(hue+2.0943951)),
                    float(0.56+0.42*std::sin(hue+4.1887902)),mask*(0.075f+0.36f*glow+0.18f*motion.flash)};
  }
  int n=0;
  for(int y=0;y<rows;++y) for(int x=0;x<cols;++x) {
    const int a=y*(cols+1)+x,b=a+1,c=a+cols+1,d=c+1;
    for(int i:std::array<int,6>{{a,b,d,a,d,c}}) idx[n++]=i;
  }
  SDL_BlendMode old=SDL_BLENDMODE_NONE; SDL_GetRenderDrawBlendMode(controlRenderer_,&old);
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_BLEND);
  auto shadow=mesh;
  const float depth=std::max(1.0f,float(r.w)*0.018f);
  for(auto& p:shadow) {
    p.position.x+=depth*0.55f; p.position.y+=depth;
    p.color=selected || owner==1 ? SDL_FColor{0.45f,0.85f,1.0f,0.65f} : SDL_FColor{0.02f,0.02f,0.05f,0.8f};
  }
  SDL_RenderGeometry(controlRenderer_,nullptr,shadow.data(),count,idx.data(),n);
  // A separate rim gives the projected face a physical enamel edge.
  auto rim=mesh;
  for(auto& v:rim) v.color={0.77f,0.47f,0.22f,1.0f};
  const float bevel=std::max(1.0f,float(r.w)*0.026f);
  for(auto& v:rim) { v.position.x+=bevel*0.48f; v.position.y+=bevel; }
  SDL_RenderGeometry(controlRenderer_,nullptr,rim.data(),count,idx.data(),n);
  const bool drawn=SDL_RenderGeometry(controlRenderer_,face,mesh.data(),count,idx.data(),n);
  if(drawn) {
    SDL_RenderGeometry(controlRenderer_,nullptr,layer.data(),count,idx.data(),n);
    const auto cue=deckboy::karasoka::cardCue(id);
    SDL_Color ink=cue.motion==0 ? SDL_Color{255,215,151,120} :
                  cue.motion==1 ? SDL_Color{150,232,255,120} :
                  cue.motion==2 ? SDL_Color{237,169,255,120} : SDL_Color{165,255,207,120};
    const int k=std::max(1,std::min(r.w,r.h)/65)+int(motion.flash*2.0f);
    for(int j=0;j<3;++j) {
      const double a=t*(1.1+cue.rhythm*0.09)+id*0.73+j*2.0943951;
      double u=0.5,v=0.48;
      switch(cue.motion) {
        case 0: u+=0.29*std::cos(a); v+=0.24*std::sin(a); break;
        case 1: u+=0.29*std::sin(a*1.7); v+=0.24*std::sin(a); break;
        case 2: u+=0.29*std::sin(a); v+=0.24*std::sin(a*2); break;
        default: u+=0.29*std::cos(a); v+=0.24*std::sin(a*0.5); break;
      }
      const auto point=deckboy::karasoka::projectCard(float(r.w),float(r.h),float(u),float(v),ax,ay);
      const int x=r.x+int(point.x), y=r.y+int(point.y);
      Primitives::fillRect(controlRenderer_,{x-k,y,3*k,k},ink);
      Primitives::fillRect(controlRenderer_,{x,y-k,k,3*k},ink);
    }
  }
  SDL_SetRenderDrawBlendMode(controlRenderer_,old);
  if(!drawn) {
    drawKarasokaCardFlat(r,id,owner,selected);
    const int e=std::max(uiScaled(18),std::min(r.w,r.h)/7);
    drawKarasokaMotif({r.x+e,r.y+e,r.w-2*e,r.h-2*e-textLineHeight(fontSmall_)},id);
  }
}
void renderKarasokaPeek(int width,int height) {
  if (karasoka_.peek<0 || karasoka_.open || tutorial_.active || showSplashOverlay_) return;
  if (!karasoka_.peekAt) karasoka_.peekAt=SDL_GetTicks();
  const Uint64 elapsed=SDL_GetTicks()-karasoka_.peekAt;
  if (elapsed>=2400) {
    karasoka_.seen[karasoka_.peek]=true;
    karasoka_.peek=-1;
    saveKarasoka();
    return;
  }
  const int ch=uiScaled(136), cw=ch*3/4, margin=uiScaled(16);
  const float enter=std::min(1.0f,static_cast<float>(elapsed)/350.0f);
  const float leave=elapsed>2000 ? static_cast<float>(elapsed-2000)/400.0f : 0.0f;
  const int x=width-cw-margin+static_cast<int>(leave*cw);
  const int y=height-ch-margin+static_cast<int>((1.0f-enter)*(1.0f-enter)*ch);
  drawKarasokaCard({x,y,cw,ch},karasoka_.peek,1,true);
}
void renderKarasoka(int width,int height) {
  if (!karasoka_.open) return;
  coverHoverTips();
  karasoka_.hits.clear();
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_BLEND);
  SDL_Color shade=pal.deep; shade.a=170;
  Primitives::fillRect(controlRenderer_,{0,0,width,height},shade);
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_NONE);
  const int w=std::min(width-uiScaled(24),uiScaled(960));
  const int h=std::min(height-uiScaled(24),uiScaled(720));
  if (w<uiScaled(320) || h<uiScaled(260)) return;
  const SDL_Rect panel {(width-w)/2,(height-h)/2,w,h};
  Primitives::drawFramedPanel(controlRenderer_,panel,pal.shellInner,pal.deep,pal.light);
  const int p=uiScaled(12), bh=uiScaled(36), gap=uiScaled(8);
  auto label=[&](SDL_Rect r,const std::string& s,SDL_Color c) {
    drawTextSafe(controlRenderer_,fontBase_,r,lessonText(s),c);
  };
  label({panel.x+p,panel.y+p,w-3*p,bh},"Karasoka Lumiso",pal.fg);
  karasokaHit({panel.x+p,panel.y+p,w/2,bh},9);
  const int right=panel.x+w-p;
  karasokaButton({right-uiScaled(80),panel.y+p,uiScaled(80),bh},"Close",1);
  if (karasoka_.reveal>=0) {
    const int id=karasoka_.reveal;
    const Uint64 elapsed=SDL_GetTicks()-karasoka_.revealAt;
    const float t=std::min(1.0f,static_cast<float>(elapsed)/650.0f);
    const int ch=std::min(h*2/3,uiScaled(360)), cw=ch*3/4;
    const auto cue=deckboy::karasoka::cardCue(id);
    const float arc=std::sin(t*3.14159265f);
    const int lift=static_cast<int>((1.0f-t)*(1.0f-t)*uiScaled(70));
    const int drift=static_cast<int>(arc*uiScaled(8+cue.rhythm*2))*(cue.motion%2 ? -1 : 1);
    const auto phrase=deckboy::karasoka::cardMotionAt(id,float(elapsed),true,false);
    const int bob=static_cast<int>(arc*uiScaled(4+cue.motion*2)+phrase.lift*uiScaled(12));
    drawKarasokaCard({panel.x+(w-cw)/2+drift,panel.y+(h-ch)/2+lift-uiScaled(20)-bob,cw,ch},id,1,true);
    const int quoteY=panel.y+(h-ch)/2+lift-uiScaled(20)+ch+uiScaled(4);
    if(quoteY+textLineHeight(fontSmall_)<panel.y+h-p-bh)
      drawCenteredTextSafe(controlRenderer_,fontSmall_,{panel.x+p,quoteY,w-2*p,textLineHeight(fontSmall_)},
        lessonText(deckboy::karasoka::characterLines[id]),pal.fgSoft);
    // A moving foil glint clipped to the card's own surface.
    const int glint=static_cast<int>((elapsed%1400)*static_cast<Uint64>(cw+ch/3)/1400)-ch/3;
    SDL_Color shine=pal.light; shine.a=85;
    SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_BLEND);
    for(int yy=0;yy<ch;yy+=std::max(1,uiScaled(3))) {
      const int xx=glint+yy/3;
      const int x0=std::max(0,xx), x1=std::min(cw,xx+std::max(1,cw/12));
      if(x1>x0) Primitives::fillRect(controlRenderer_,{panel.x+(w-cw)/2+x0,
          panel.y+(h-ch)/2+lift+yy,x1-x0,std::min(ch-yy,std::max(1,uiScaled(3)))},shine);
    }
    SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_NONE);
    karasokaButton({panel.x+(w-uiScaled(130))/2,panel.y+h-p-bh,uiScaled(130),bh},"Continue",2,0,true);
    return;
  }
  const int tabY=panel.y+p+bh+gap, tw=(w-2*p-2*gap)/3;
  const char* tabs[3]={"Card Pocket","Table","Rules"};
  for (int i=0;i<3;++i) karasokaButton({panel.x+p+i*(tw+gap),tabY,tw,bh},tabs[i],3,i,karasoka_.tab==i);
  const int y=tabY+bh+gap, bottom=panel.y+h-p;
  if (karasoka_.tab==0) {
    int count=0; for(bool b:karasoka_.owned) if(b) ++count;
    drawTextSafe(controlRenderer_,fontBase_,{panel.x+p,y,w-2*p,bh},
                 deckboy::core::i18n::translate("Collected")+": "+std::to_string(count)+" / "+
                 std::to_string(visibleKarasokaCount()),pal.fg,false);
    const int top=y+bh+gap, avail=bottom-top-bh-gap;
    const int cols=3, rows=2, cw=(w-2*p-2*gap)/cols, ch=(avail-gap)/rows;
    for (int n=0;n<6;++n) {
      const int ordinal=karasoka_.page*6+n;
      const int id=visibleKarasokaId(ordinal);
      if(id<0) break;
      SDL_Rect r {panel.x+p+(n%cols)*(cw+gap),top+(n/cols)*(ch+gap),cw,ch};
      const bool chosen=karasoka_.selected>=0 && karasoka_.deck[karasoka_.selected]==id;
      const int cardW=std::min(r.w,r.h*3/4);
      r.x+=(r.w-cardW)/2; r.w=cardW;
      drawKarasokaCard(r,id,0,chosen || (karasoka_.pocketKeyboard && karasoka_.pocketCursor==ordinal),!karasoka_.owned[id]);
      karasokaHit(r,4,id);
    }
    karasokaButton({panel.x+p,bottom-bh,uiScaled(88),bh},"Previous",5,-1);
    karasokaButton({panel.x+p+uiScaled(88)+gap,bottom-bh,uiScaled(88),bh},"Next",5,1);
    label({panel.x+p+uiScaled(176)+2*gap,bottom-bh,uiScaled(75),bh},
          std::to_string(karasoka_.page+1)+"/"+std::to_string((visibleKarasokaCount()+5)/6),pal.fgSoft);
    const int slotW=std::min(uiScaled(88),(w-uiScaled(210))/5);
    for(int i=0;i<5;++i) {
      SDL_Rect r {right-5*slotW+i*slotW,bottom-bh,slotW-gap/2,bh};
      karasokaButton(r,std::to_string(i+1)+": "+deckboy::karasoka::cards[karasoka_.deck[i]].name,6,i,karasoka_.selected==i);
    }
  } else if (karasoka_.tab==1) {
    if(karasoka_.playing && karasoka_.intro>=0) {
      const int id=karasoka_.intro, ch=std::min(uiScaled(220),std::max(uiScaled(90),h/3)), cw=ch*3/4;
      SDL_Rect card{panel.x+(w-cw)/2,y+gap,cw,ch};
      drawKarasokaCard(card,id,2,true);
      int yy=card.y+card.h+gap;
      const auto quote=lessonText(deckboy::karasoka::characterLines[id]);
      for(const auto& line:codeWrapText(fontBase_,quote,w-2*p)) {
        if(yy+textLineHeight(fontBase_)>bottom-bh-gap) break;
        drawTextSafe(controlRenderer_,fontBase_,{panel.x+p,yy,w-2*p,textLineHeight(fontBase_)},line,pal.fg,false);
        yy+=textLineHeight(fontBase_);
      }
      karasokaButton({panel.x+(w-uiScaled(140))/2,bottom-bh,uiScaled(140),bh},"Continue",17,0,true);
      return;
    }
    if (!karasoka_.playing) {
      label({panel.x+p,y,w-2*p,bh},"Choose five cards in Card Pocket, then start a match.",pal.fg);
      if(!karasoka_.starterGranted) {
        label({panel.x+p,y+bh+gap,w-2*p,bh},lessonText("Accept a guest's invitation in a lesson to get your starter deck."),pal.fgSoft);
        if(karasoka_.inviteAnswer==1)
          karasokaButton({panel.x+p,y+2*(bh+gap),uiScaled(180),bh},"Claim starter deck",16);
        return;
      }
      label({panel.x+p,y+bh+gap,w-2*p,bh},lessonText(karasokaComplete()?"Master table unlocked":"Practice table"),pal.fgSoft);
      karasokaButton({panel.x+p,y+2*(bh+gap),uiScaled(170),bh},"Start match",7,0,true);
      if(karasokaComplete())
        karasokaButton({panel.x+p+uiScaled(170)+gap,y+2*(bh+gap),uiScaled(180),bh},"Master match",12);
      if(karasoka_.boss>=0) {
        const int id=karasoka_.boss;
        const int level=deckboy::karasoka::bossLevel(id,karasoka_.completedLessons);
        label({panel.x+p,y+3*(bh+gap),w-2*p,bh},
          deckboy::core::i18n::format("{1} - Level {2} - {3}% card drop",
            {deckboy::karasoka::cards[id].name,std::to_string(level+1),
             std::to_string(deckboy::karasoka::dropChance(level,id))})+
          (deckboy::karasoka::ultraRare(id) ? " - "+lessonText("Ultra rare") : ""),pal.fg);
        const int by=y+4*(bh+gap);
        karasokaButton({panel.x+p,by,uiScaled(80),bh},"Previous",14,-1);
        karasokaButton({panel.x+p+uiScaled(80)+gap,by,uiScaled(80),bh},"Next",14,1);
        karasokaButton({panel.x+p+2*(uiScaled(80)+gap),by,uiScaled(150),bh},"Fight boss",15,0,true);
      } else label({panel.x+p,y+3*(bh+gap),w-2*p,bh},"Complete a lesson to unlock its boss.",pal.fgSoft);
    } else {
      const auto& b=karasoka_.board;
      const std::string result=karasoka_.lastDrop ?
        deckboy::core::i18n::format("You win! Card found: {1}",{deckboy::karasoka::cards[karasoka_.matchBoss].name}) :
        (b.score(1)>b.score(2) ? "You win" : "Opponent wins");
      label({panel.x+p,y,w-2*p,bh},karasoka_.finished?result:
            (b.turn==1?"Choose a card, then a square":"Opponent is thinking"),pal.fg);
      const int top=y+bh+gap;
      const int handSpace=std::min(uiScaled(150),std::max(0,(bottom-top)/3));
      const int side=std::min((bottom-top-bh-gap*3-handSpace)/3,(w-2*p)/4);
      if(side<uiScaled(36)) return;
      const int bx=panel.x+(w-3*side)/2;
      for(int sq=0;sq<9;++sq) {
        SDL_Rect r {bx+(sq%3)*side,top+(sq/3)*side,side-gap/2,side-gap/2};
        const auto c=b.cells[sq];
        SDL_Texture* tile=karasokaArtTexture(sq,true);
        const SDL_FRect tileDst{float(r.x),float(r.y),float(r.w),float(r.h)};
        const bool tileDrawn=tile && SDL_RenderTexture(controlRenderer_,tile,nullptr,&tileDst);
        if(!tileDrawn) Primitives::drawFramedPanel(controlRenderer_,r,pal.dark,pal.deep,pal.mid);
        if(c.owner) {
          const int inset=tileDrawn ? std::max(1,r.w/12) : 0;
          SDL_Rect card{r.x+inset,r.y+inset,r.w-2*inset,r.h-2*inset};
          drawKarasokaCard(card,c.card,c.owner,c.owner==1);
          if(c.shield) {
            const auto face=deckboy::karasoka::fitCardRect(r.x,r.y,r.w,r.h);
            const int mark=std::min(uiScaled(20),face.w/4);
            if(mark>0) drawCenteredTextSafe(controlRenderer_,fontSmall_,
              {face.x+face.w-mark,face.y,mark,mark},"+",pal.light);
          }
        }
        else {
          // Show only the immediate, public captures of the selected card.
          if(!karasoka_.finished && b.turn==1 && karasoka_.selected>=0 &&
             b.legal({karasoka_.selected,sq})) {
            auto preview=b;
            if(preview.play({karasoka_.selected,sq})) {
              const int captures=preview.score(1)-b.score(1)-1;
              if(captures>0) drawCenteredTextSafe(controlRenderer_,fontBase_,r,
                "+"+std::to_string(captures),pal.light);
            }
          }
          if(sq==karasoka_.cursor) {
            const int line=std::max(1,uiScaled(2));
            Primitives::fillRect(controlRenderer_,{r.x,r.y,r.w,line},pal.light);
            Primitives::fillRect(controlRenderer_,{r.x,r.y+r.h-line,r.w,line},pal.light);
          }
        }
        karasokaHit(r,8,sq);
      }
      const int handY=top+3*side+gap, handW=(w-2*p-4*gap)/5, handH=std::max(0,bottom-bh-gap-handY);
      for(int i=0;i<5;++i) {
        if(b.used[0][i]) continue;
        SDL_Rect r {panel.x+p+i*(handW+gap),handY,handW,handH};
        const int cardW=std::min(r.w,r.h*3/4);
        r.x+=(r.w-cardW)/2; r.w=cardW;
        drawKarasokaCard(r,karasoka_.deck[i],1,karasoka_.selected==i);
        karasokaHit(r,10,i);
      }
      karasokaButton({panel.x+p,bottom-bh,uiScaled(125),bh},karasoka_.finished?"Back to table":"End match",11);
      drawTextSafe(controlRenderer_,fontBase_,{panel.x+p+uiScaled(140),bottom-bh,w-uiScaled(300),bh},
          deckboy::core::i18n::translate("You")+" "+std::to_string(b.score(1))+"  /  "+
          deckboy::core::i18n::translate("Opponent")+" "+std::to_string(b.score(2)),pal.fg,false);
    }
  } else {
    const char* lines[]={
      "Each player brings five cards. Take turns placing one on the 3 by 3 table.",
      "When your edge is higher than the adjacent enemy edge, that card flips to your side.",
      "Equal edges hold. Flips do not chain. Cards never rotate.",
      "After nine placements, the player with more cards wins.",
      "Finish a lesson to unlock its guest as a boss. Winning has a chance to earn their card; hidden discoveries still grant cards.",
      "Select a deck slot in Card Pocket, then select an owned card to replace it. Bosses search deeper as you progress.",
      "Paladin (P): enters with a shield. The first capture attempt removes it instead of flipping the card.",
      "Rogue (R): equal facing edges also capture. Bard (B): gains two attack points with an ally in the same row or column.",
      "Witch (W): breaks shields and gains one after capturing. Other attacks consume shields.",
      "Try Paladin for territory, Rogue for ties, Bard for connected plays, or Witch for momentum.",
      "Each card shows its role. Bonuses apply only when the card is placed.",
    };
    int yy=y;
    const int lineH=std::max(textLineHeight(fontBase_),uiScaled(22));
    for(int n=karasoka_.rulePage*3;n<karasoka_.rulePage*3+3;++n) {
      for(const auto& line:codeWrapText(fontBase_,lessonText(lines[n]),w-2*p)) {
        if(yy+lineH>bottom-bh-gap) break;
        drawTextSafe(controlRenderer_,fontBase_,{panel.x+p,yy,w-2*p,lineH},line,pal.fg,false); yy+=lineH;
      }
      yy+=gap;
    }
    const int ch=std::min(uiScaled(145),bottom-bh-2*gap-yy);
    if(ch>=uiScaled(70)) {
      const int cw=ch*3/4, x=panel.x+(w-2*cw-uiScaled(42))/2;
      drawKarasokaCard({x,yy,cw,ch},0,1,false);
      drawCenteredTextSafe(controlRenderer_,fontBase_,{x+cw,yy,uiScaled(42),ch},">",pal.light);
      drawKarasokaCard({x+cw+uiScaled(42),yy,cw,ch},1,2,false);
    }
    karasokaButton({panel.x+p,bottom-bh,uiScaled(88),bh},"Previous",13,-1);
    karasokaButton({panel.x+p+uiScaled(88)+gap,bottom-bh,uiScaled(88),bh},"Next",13,1);
    label({panel.x+p+uiScaled(176)+2*gap,bottom-bh,uiScaled(75),bh},
          std::to_string(karasoka_.rulePage+1)+"/4",pal.fgSoft);
  }
}
bool handleKarasokaClick(int x,int y) {
  if (!karasoka_.open) return false;
  for(const auto& hit:karasoka_.hits) {
    if(!pointInRect(x,y,hit.rect)) continue;
    const int v=hit.value;
    switch(hit.action) {
      case 1: closeKarasoka(); break;
      case 2: karasokaNextReveal(); break;
      case 3: karasoka_.tab=v; karasoka_.selected=-1; break;
      case 4: karasokaToggleDeck(v); break;
      case 5: karasoka_.page=std::clamp(karasoka_.page+v,0,(visibleKarasokaCount()-1)/6);
               karasoka_.pocketCursor=karasoka_.page*6; karasoka_.pocketKeyboard=false; break;
      case 6: karasoka_.selected=v; break;
      case 7: startKarasoka(); break;
      case 8: karasokaPlayAt(v); break;
      case 9: if(++karasoka_.sealTaps>=3) { karasoka_.sealTaps=0; karasokaSecret(1); if(karasoka_.reveal<0) karasokaNextReveal(); } break;
      case 10: if(!karasoka_.finished && !karasoka_.board.used[0][v]) karasoka_.selected=v; break;
      case 12: startKarasoka(true); break;
      case 13: karasoka_.rulePage=std::clamp(karasoka_.rulePage+v,0,3); break;
      case 14: cycleKarasokaBoss(v<0?-1:1); break;
      case 15: if(karasoka_.boss>=0) startKarasoka(false,karasoka_.boss); break;
      case 17: karasoka_.intro=-1; playUiSound(UiSoundEffect::Take); break;
      case 11: karasoka_.playing=false; karasoka_.finished=false; karasoka_.selected=-1;
               karasokaNextReveal(); break;
    }
    return true;
  }
  return true;
}
bool handleKarasokaKey(SDL_Keycode key,bool repeat) {
  if (!karasoka_.open) return false;
  if (repeat) return true;
  if (key==SDLK_ESCAPE) { closeKarasoka(); return true; }
  if (karasoka_.reveal>=0) {
    if(key==SDLK_RETURN || key==SDLK_SPACE) karasokaNextReveal();
    return true;
  }
  if(key==SDLK_TAB) {
    karasoka_.tab=(karasoka_.tab+1)%3;
    karasoka_.selected=-1;
    return true;
  }
  if(karasoka_.tab==0) {
    if(key>=SDLK_1 && key<=SDLK_5) karasoka_.selected=static_cast<int>(key-SDLK_1);
    int step=key==SDLK_LEFT?-1:key==SDLK_RIGHT?1:key==SDLK_UP?-3:key==SDLK_DOWN?3:0;
    if(step) {
      karasoka_.pocketCursor=std::clamp(karasoka_.pocketCursor+step,0,visibleKarasokaCount()-1);
      karasoka_.page=karasoka_.pocketCursor/6;
      karasoka_.pocketKeyboard=true;
    }
    if(key==SDLK_RETURN || key==SDLK_SPACE) karasokaToggleDeck(visibleKarasokaId(karasoka_.pocketCursor));
    return true;
  }
  if(karasoka_.tab==2) {
    if(key==SDLK_LEFT || key==SDLK_PAGEUP) karasoka_.rulePage=std::max(0,karasoka_.rulePage-1);
    if(key==SDLK_RIGHT || key==SDLK_PAGEDOWN) karasoka_.rulePage=std::min(3,karasoka_.rulePage+1);
    return true;
  }
  if(karasoka_.tab==1) {
    if (karasoka_.playing && karasoka_.intro>=0) {
      if(key==SDLK_RETURN || key==SDLK_SPACE) karasoka_.intro=-1;
      return true;
    }
    if(!karasoka_.playing) {
      if(key==SDLK_LEFT) cycleKarasokaBoss(-1);
      else if(key==SDLK_RIGHT) cycleKarasokaBoss(1);
      else if(key==SDLK_B && karasoka_.boss>=0) startKarasoka(false,karasoka_.boss);
      else if(key==SDLK_M && karasokaComplete()) startKarasoka(true);
      else if(key==SDLK_RETURN || key==SDLK_SPACE) startKarasoka();
      return true;
    }
    if(karasoka_.finished) {
      if(key==SDLK_RETURN || key==SDLK_SPACE) {
        karasoka_.playing=false; karasoka_.finished=false; karasoka_.selected=-1; karasokaNextReveal();
      }
      return true;
    }
    if(key>=SDLK_1 && key<=SDLK_5) {
      int slot=static_cast<int>(key-SDLK_1);
      if(!karasoka_.board.used[0][slot]) karasoka_.selected=slot;
    }
    if(key==SDLK_LEFT) karasoka_.cursor=std::max(0,karasoka_.cursor-1);
    if(key==SDLK_RIGHT) karasoka_.cursor=std::min(8,karasoka_.cursor+1);
    if(key==SDLK_UP) karasoka_.cursor=std::max(0,karasoka_.cursor-3);
    if(key==SDLK_DOWN) karasoka_.cursor=std::min(8,karasoka_.cursor+3);
    if(key==SDLK_RETURN || key==SDLK_SPACE) karasokaPlayAt(karasoka_.cursor);
  }
  return true;
}
