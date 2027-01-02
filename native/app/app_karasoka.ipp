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
  bool soundLoaded = false, soundPending = false;
  std::vector<Uint8> sound;
  std::array<bool,9> secrets {};
  std::array<bool,deckboy::karasoka::cardCount> seen {}, owned {}, earned {}, bossUnlocked {};
  std::array<int,deckboy::karasoka::cardCount> attempts {};
  std::array<bool,3> endGates {}, endWins {};
  std::array<int,5> deck {{0,1,2,3,4}};
  deckboy::karasoka::Board board;
  struct Hit { SDL_Rect rect; int action; int value; };
  std::vector<Hit> hits;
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
void karasokaRevealSound() {
  if (!project_.uiSoundsEnabled || !uiAudioStream_) return;
  if (SDL_GetTicks()<uiJingleUntilMs_) { karasoka_.soundPending=true; return; }
  if (!karasoka_.soundLoaded) {
    karasoka_.soundLoaded=true;
    SDL_AudioSpec src {}, dst {};
    dst.freq=kAudioRate; dst.format=kAudioFormat; dst.channels=kAudioChannels;
    Uint8* wav=nullptr; Uint32 wavLen=0;
    const std::string path=(Paths::dataDir()/"ui"/"karasoka-reveal.wav").string();
    if (SDL_LoadWAV(path.c_str(),&src,&wav,&wavLen)) {
      Uint8* converted=nullptr; int size=0;
      if (SDL_ConvertAudioSamples(&src,wav,static_cast<int>(wavLen),&dst,&converted,&size) && size>0) {
        karasoka_.sound.assign(static_cast<std::size_t>(size),0);
        if(!SDL_MixAudio(karasoka_.sound.data(),converted,dst.format,static_cast<Uint32>(size),0.14f))
          karasoka_.sound.clear();
      }
      SDL_free(converted); SDL_free(wav);
    }
  }
  if (!karasoka_.sound.empty()) {
    if(const char* capture=std::getenv("DECKBOY_UI_SOUND_CAPTURE"); capture && *capture) {
      if(std::FILE* file=std::fopen(capture,"ab")) {
        std::fwrite(karasoka_.sound.data(),1,karasoka_.sound.size(),file); std::fclose(file);
      }
    }
    SDL_ClearAudioStream(uiAudioStream_);
    SDL_PutAudioStreamData(uiAudioStream_,karasoka_.sound.data(),static_cast<int>(karasoka_.sound.size()));
    deckboySetAudioPaused(uiAudioStream_,false);
  } else {
    queueDmgPattern({{0,880,0,65,0.25,8},{0,1174.7,65,65,0.25,8},
                    {0,1568,130,130,0.25,7},{1,220,210,110,0.5,8}},0.075f);
  }
}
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
    karasokaRevealSound();
    triggerToast("New card in Card Pocket", ToastKind::Help, kToastReadableMs);
  }
}
void karasokaSecret(int secret) {
  loadKarasoka();
  if (secret<1 || secret>8 || karasoka_.secrets[secret]) return;
  karasoka_.secrets[secret]=true;
  refreshKarasoka();
  if (karasoka_.inviteAnswer != 2) { saveKarasoka(); return; }
  for(int i=0;i<deckboy::karasoka::cardCount;++i)
    if(deckboy::karasoka::cards[i].secret==secret) { karasokaPeek(i); break; }
  saveKarasoka();
  karasokaRevealSound();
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
      karasokaRevealSound();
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
  karasoka_.aiAt=0;
  playUiSound(UiSoundEffect::Take);
}
void serviceKarasoka() {
  if (karasoka_.soundPending && SDL_GetTicks()>=uiJingleUntilMs_) {
    karasoka_.soundPending=false;
    karasokaRevealSound();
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
    }
    return;
  }
  if (b.turn==2 && SDL_GetTicks()>=karasoka_.aiAt) {
    b.play(karasoka_.matchBoss>=0 ? b.bestBossMove(karasoka_.matchLevel) : b.bestBossMove(karasoka_.master ? 3 : 1));
    playUiSound(UiSoundEffect::Take);
  }
}
void karasokaPlayAt(int square) {
  if (!karasoka_.playing || karasoka_.finished || karasoka_.board.turn!=1) return;
  if (karasoka_.board.play({karasoka_.selected,square})) {
    karasoka_.selected=-1;
    karasoka_.aiAt=SDL_GetTicks()+380;
    playUiSound(UiSoundEffect::Take);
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
// Each face has its own portrait. Abstract concepts get an original little
// instrument face; the teachers and lesson guests reuse their existing art.
void drawKarasokaFace(SDL_Rect r,int id) {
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
      case 4: variant=0; break; case 23: variant=1; break;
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
void drawKarasokaCard(SDL_Rect r,int id,int owner,bool selected,bool locked=false) {
  if (id<0 || id>=deckboy::karasoka::cardCount || r.w<uiScaled(24) || r.h<uiScaled(42)) return;
  const SDL_Color rim=selected || owner==1 ? pal.light : pal.mid;
  Primitives::drawFramedPanel(controlRenderer_,r,pal.tile,pal.deep,rim);
  const int pad=std::max(uiScaled(3),std::min(r.w,r.h)/22);
  const int edge=std::max(uiScaled(18),std::min(r.w,r.h)/7);
  const int nameH=std::max(textLineHeight(fontSmall_),uiScaled(18));
  SDL_Rect art {r.x+edge,r.y+edge,r.w-2*edge,r.h-2*edge-nameH};
  if (art.w>0 && art.h>0) {
    if (locked) {
      Primitives::fillRect(controlRenderer_,art,pal.dark);
      drawCenteredTextSafe(controlRenderer_,fontBase_,art,"?",pal.fgSoft);
    } else drawKarasokaFace(art,id);
  }
  const SDL_Rect pip[4]={{r.x+(r.w-edge)/2,r.y+pad/2,edge,edge},
                         {r.x+r.w-edge-pad/2,r.y+(r.h-nameH)/2-edge/2,edge,edge},
                         {r.x+(r.w-edge)/2,r.y+r.h-nameH-edge-pad/2,edge,edge},
                         {r.x+pad/2,r.y+(r.h-nameH)/2-edge/2,edge,edge}};
  if(!locked) {
    const int z=std::max(uiScaled(14),edge);
    SDL_Rect badge{r.x+pad,r.y+pad,z,z};
    Primitives::fillRect(controlRenderer_,badge,pal.deep);
    drawCenteredTextSafe(controlRenderer_,fontSmall_,badge,
      deckboy::karasoka::styleGlyph(deckboy::karasoka::style(id)),pal.light);
    const auto e=deckboy::karasoka::edges(id);
    for(int d=0;d<4;++d) {
      Primitives::fillRect(controlRenderer_,pip[d],pal.deep);
      drawCenteredTextSafe(controlRenderer_,fontSmall_,pip[d],std::to_string(e[d]),pal.light);
    }
  }
  drawCenteredTextSafe(controlRenderer_,fontSmall_,{r.x+pad,r.y+r.h-nameH-pad/2,r.w-2*pad,nameH},
                       locked?"Undiscovered":deckboy::karasoka::cards[id].name,
                       selected?pal.light:pal.fg,locked);
  if(owner>0) {
    const int mark=std::max(uiScaled(4),pad);
    Primitives::fillRect(controlRenderer_,{r.x+pad,r.y+pad,mark,mark},owner==1?pal.light:pal.mid);
  }
  if(selected) {
    const int line=std::max(1,uiScaled(2));
    Primitives::fillRect(controlRenderer_,{r.x,r.y,r.w,line},pal.light);
    Primitives::fillRect(controlRenderer_,{r.x,r.y+r.h-line,r.w,line},pal.light);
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
    const int lift=static_cast<int>((1.0f-t)*(1.0f-t)*uiScaled(70));
    drawKarasokaCard({panel.x+(w-cw)/2,panel.y+(h-ch)/2+lift-uiScaled(20),cw,ch},id,1,true);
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
        if(c.owner) {
          drawKarasokaCard(r,c.card,c.owner,c.owner==1);
          if(c.shield) drawCenteredTextSafe(controlRenderer_,fontSmall_,
            {r.x+r.w-uiScaled(22),r.y,uiScaled(22),uiScaled(20)},"+",pal.light);
        }
        else {
          Primitives::drawFramedPanel(controlRenderer_,r,pal.dark,pal.deep,pal.mid);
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
      "Mix roles or specialize. Every card has twelve printed edge points."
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
