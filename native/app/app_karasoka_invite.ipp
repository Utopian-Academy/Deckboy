// SPDX-License-Identifier: GPL-3.0-or-later
// An optional card-game lesson inside a guest's normal lesson. The parent
// tutorial remains active and its step is never advanced by this interlude.
void maybeKarasokaInvite() {
  if(!tutorial_.active || tutorial_.lesson<=0 || tutorial_.step<1 ||
     tutorial_.step+1>=tutorialStepCount() || karasoka_.inviteStage) return;
  const TutorialLine line=tutorialLineNow();
  if(!line.guestName || !line.guest) return;
  loadKarasoka();
  if(karasoka_.inviteAnswer) return;
  for(int id=5;id<deckboy::karasoka::cardCount;++id) {
    const auto& card=deckboy::karasoka::cards[id];
    if(!deckboy::karasoka::isLessonGuest(id) || id%3!=1 || card.portrait[0]=='@' ||
       std::string_view(card.portrait)!=line.guestName || karasoka_.consideredThisLesson[id]) continue;
    // One roll per eligible guest per lesson visit, not one roll per
    // render frame. Otherwise even a small chance becomes almost certain.
    karasoka_.consideredThisLesson[id]=true;
    static std::mt19937 inviteRng{std::random_device{}()};
    if(std::uniform_int_distribution<int>(0,11)(inviteRng)!=0) return;
    karasoka_.inviteGuest=id;
    karasoka_.inviteStage=1;
    karasoka_.inviteWrong=false;
    playUiSound(UiSoundEffect::Navigate);
    return;
  }
}
void closeKarasokaInvite() {
  karasoka_.inviteStage=0; karasoka_.inviteGuest=-1; karasoka_.inviteWrong=false;
  playUiSound(UiSoundEffect::Navigate);
}
void karasokaInviteAction(int action) {
  const int stage=karasoka_.inviteStage;
  if(stage==1) {
    if(action==0) { karasoka_.inviteAnswer=1; saveKarasoka(); closeKarasokaInvite(); }
    else if(action==1) {
      karasoka_.inviteAnswer=2; karasoka_.starterGranted=true;
      refreshKarasoka(); saveKarasoka(); karasoka_.inviteStage=2;
    }
  } else if(stage==2 && action==2) {
    karasoka_.inviteStage=3; karasoka_.inviteWrong=false;
  } else if(stage==3 && (action==0 || action==1)) {
    if(action==0) { karasoka_.inviteStage=4; karasoka_.inviteWrong=false; }
    else karasoka_.inviteWrong=true;
  } else if(stage==4 && action==2) closeKarasokaInvite();
}
bool handleKarasokaInviteClick(int x,int y) {
  for(int i=0;i<3;++i) if(pointInRect(x,y,karasoka_.inviteButtons[i])) {
    karasokaInviteAction(i); return true;
  }
  return true;
}
bool handleKarasokaInviteKey(SDL_Keycode key) {
  if(key==SDLK_ESCAPE) { closeKarasokaInvite(); return true; }
  if(karasoka_.inviteStage==1) {
    if(key==SDLK_Y || key==SDLK_RETURN) karasokaInviteAction(1);
    else if(key==SDLK_N) karasokaInviteAction(0);
  } else if(karasoka_.inviteStage==3) {
    if(key==SDLK_1) karasokaInviteAction(0);
    else if(key==SDLK_2) karasokaInviteAction(1);
  } else if(key==SDLK_RETURN || key==SDLK_SPACE) karasokaInviteAction(2);
  return true;
}
void renderKarasokaInvite(int width,int height) {
  if(karasoka_.inviteGuest<0) { closeKarasokaInvite(); return; }
  karasoka_.inviteButtons={};
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_BLEND);
  SDL_Color shade=pal.deep; shade.a=185;
  Primitives::fillRect(controlRenderer_,{0,0,width,height},shade);
  SDL_SetRenderDrawBlendMode(controlRenderer_,SDL_BLENDMODE_NONE);
  const int w=std::min(width-uiScaled(24),uiScaled(880));
  const int h=std::min(height-uiScaled(24),uiScaled(610));
  if(w<uiScaled(280) || h<uiScaled(240)) return;
  SDL_Rect box{(width-w)/2,(height-h)/2,w,h};
  Primitives::drawFramedPanel(controlRenderer_,box,pal.shellInner,pal.deep,pal.light);
  const int pad=uiScaled(16), gap=uiScaled(8), bh=uiScaled(38);
  const int guest=karasoka_.inviteGuest;
  auto button=[&](int i,SDL_Rect r,const char* text) {
    karasoka_.inviteButtons[i]=r;
    Primitives::drawFramedPanel(controlRenderer_,r,pal.tile,pal.deep,pal.light);
    drawCenteredTextSafe(controlRenderer_,fontSmall_,r,lessonText(text),pal.fg);
  };
  drawTextSafe(controlRenderer_,fontBase_,{box.x+pad,box.y+pad,w-2*pad,bh},
               lessonText("Karasoka: a lesson within the lesson"),pal.light);
  const int portrait=std::min(uiScaled(92),std::max(uiScaled(42),h/5));
  const int col=(w-2*pad)/3;
  int py=box.y+pad+bh+gap;
  const char* names[]={"DR. PIXEL","PROF. VIDEO",deckboy::karasoka::cards[guest].portrait};
  for(int i=0;i<3;++i) {
    SDL_Rect face{box.x+pad+i*col+(col-portrait)/2,py,portrait,portrait};
    if(i<2) drawTutorialPortrait(face,i==0,false);
    else if(!drawGuestPortrait(face,names[i],true)) drawKarasokaFace(face,guest);
    drawCenteredTextSafe(controlRenderer_,fontSmall_,{box.x+pad+i*col,py+portrait,col,bh},
                         i==2 ? deckboy::karasoka::cards[guest].name : names[i],pal.fgSoft);
  }
  const char* pixel="Another lesson? We are already teaching a lesson, skapi.";
  const char* prof="Please do not build a card game in my patch bay.";
  const char* guestLine="Do you like card games?";
  switch(karasoka_.inviteStage) {
    case 1: break;
    case 2: guestLine="Here is your starter deck. Five cards, four edges each.";
            pixel="Fine. A very small lesson inside our lesson.";
            prof="I am still here, you know."; break;
    case 3: guestLine=karasoka_.inviteWrong ? "Try the higher edge." : "Which north edge beats 3?";
            pixel="Look at the numbers on the edges.";
            prof="Finally, a question with numbers."; break;
    case 4: guestLine="Nine placements decide the winner. Beat a guest for a chance at their card.";
            pixel="Now back to our show, skapi.";
            prof="I have been waiting very patiently."; break;
  }
  int y=py+portrait+bh+gap;
  const int lineH=textLineHeight(fontBase_);
  const char* lines[]={pixel,prof,guestLine};
  for(int speaker=0;speaker<3;++speaker) {
    const std::string spoken=std::string(names[speaker])+": "+lessonText(lines[speaker]);
    for(const auto& wrapped:codeWrapText(fontBase_,spoken,w-2*pad)) {
      if(y+lineH>box.y+h-bh-2*pad) break;
      drawTextSafe(controlRenderer_,fontBase_,{box.x+pad,y,w-2*pad,lineH},wrapped,pal.fg,false);
      y+=lineH;
    }
    y+=gap;
  }
  if(karasoka_.inviteStage==3) {
    const int ch=std::min(uiScaled(130),std::max(0,box.y+h-bh-2*pad-y-gap));
    if(ch>=uiScaled(60)) {
      const int cw=ch*3/4;
      drawKarasokaCard({box.x+w/2-cw-gap,y,cw,ch},0,1,false);
      drawKarasokaCard({box.x+w/2+gap,y,cw,ch},1,1,false);
    }
  }
  const int by=box.y+h-pad-bh, bw=std::min(uiScaled(150),(w-2*pad-gap)/2);
  if(karasoka_.inviteStage==1) {
    button(0,{box.x+w/2-bw-gap,by,bw,bh},"No");
    button(1,{box.x+w/2+gap,by,bw,bh},"Yes");
  } else if(karasoka_.inviteStage==3) {
    button(0,{box.x+w/2-bw-gap,by,bw,bh},"Card 1");
    button(1,{box.x+w/2+gap,by,bw,bh},"Card 2");
  } else button(2,{box.x+(w-bw)/2,by,bw,bh},
                karasoka_.inviteStage==4 ? "Back to lesson" : "Continue");
}