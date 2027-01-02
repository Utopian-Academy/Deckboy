# SPDX-License-Identifier: GPL-3.0-or-later
"""Check Karasoka's lesson coverage, audio asset and catalogue entries.
Coverage is not native-speaker approval. The existing #unverified flags remain.
"""
from pathlib import Path
import re, wave, struct, sys
ROOT=Path(__file__).resolve().parents[1]
LANGS="ar bg ckb da de el es-CU es fa fi fr gd haw hi is it ja kab kmr ko lo lt lum nl pap-AW pl pt-BR ru tr uk vi zgh zh-Hans zh-Hant zu".split()
KEYS=["Card Pocket","Table","Rules","Start match","Master match","Practice table","Master table unlocked","You win","Opponent wins","Choose a card, then a square","Opponent is thinking","End match","Back to table","Undiscovered","New card in Card Pocket","Select a deck slot first","Choose five cards in Card Pocket, then start a match.","Each player brings five cards. Take turns placing one on the 3 by 3 table.","When your edge is higher than the adjacent enemy edge, that card flips to your side.","Equal edges hold. Flips do not chain. Cards never rotate.","After nine placements, the player with more cards wins.","Finish lessons and find discoveries to collect cards. All cards have equal total edge points.","Select a deck slot in Card Pocket, then select an owned card to replace it.","You","Opponent","Collected"]
KEYS += (ROOT/"tools/karasoka_i18n_keys.txt").read_text(encoding="utf-8").splitlines()
keep={}
for line in (ROOT/'tools/i18n_keep_english.txt').read_text(encoding='utf-8-sig').splitlines():
 if line and not line.startswith('#') and '\t' in line:
  lang,key=line.split('\t',1); keep.setdefault(lang,set()).add(key)
errors=[]
for lang in LANGS:
 lines=(ROOT/'data/lang'/f'{lang}.tsv').read_text(encoding='utf-8-sig').splitlines()
 cat={}
 for line in lines:
  if line.startswith('#') or '\t' not in line: continue
  key,value=line.split('\t',1)
  cat.setdefault(key,value)
 for key in KEYS:
  if not cat.get(key,'').strip() and key not in keep.get(lang,set())|keep.get('*',set()):
   errors.append(f'{lang}: {key}')
  if re.search(r'\[(?:VAR|KEEP)\d+\]',cat.get(key,'')):
   errors.append(f'{lang}: leaked template marker in {key}')
 if lang in ('kab','zgh') and '#unverified' not in lines:
  errors.append(f'{lang}: missing native-review warning')
 if '--require-native' in sys.argv and '#unverified' in lines:
  errors.append(f'{lang}: native review required')
source=(ROOT/'native/app/app_lesson_scripts.ipp').read_text(encoding='utf-8-sig')
lessons=set(re.findall(r'l\.id\s*=\s*"([^"]+)"',source))
cards=(ROOT/'native/core/karasoka.hpp').read_text(encoding='utf-8')
covered=set(re.findall(r'\{"[^"]+",\s*"[^"]+",\s*"([^"]+)",\s*0\}',cards))
if lessons!=covered: errors.append(f'lesson mismatch: missing {lessons-covered}, extra {covered-lessons}')
with wave.open(str(ROOT/'data/ui/karasoka-reveal.wav'),'rb') as w:
 if (w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes())!=(2,2,48000,43200):
  errors.append('unexpected reveal audio format')
 samples=w.readframes(w.getnframes())
 if not samples or max(abs(x[0]) for x in struct.iter_unpack('<h',samples))>25000:
  errors.append('invalid reveal level')
if errors:
 print('\n'.join(errors)); sys.exit(1)
print(f'Karasoka: {len(KEYS)} keys x {len(LANGS)} catalogues, {len(lessons)} lessons, audio format passed; native review separate.')
