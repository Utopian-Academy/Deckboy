/*{
  "ISFVSN":"2",
  "DESCRIPTION":"Spectrum Prism — two stereo rings of phosphor with a quiet calibration graticule. Listens to Deckboy's active input, otherwise the focused playing playlist.",
  "CREDIT":"Deckboy Contributors",
  "CATEGORIES":["Audio Reactive","Generator"],
  "INPUTS":[
    {"NAME":"spectrum","TYPE":"audioFFT","MAX":128},
    {"NAME":"drive","TYPE":"float","DEFAULT":1.5,"MIN":0.1,"MAX":8.0},
    {"NAME":"spin","TYPE":"float","DEFAULT":0.05,"MIN":-1.0,"MAX":1.0},
    {"NAME":"leftColour","TYPE":"color","DEFAULT":[0.08,0.85,1.0,1.0]},
    {"NAME":"rightColour","TYPE":"color","DEFAULT":[1.0,0.32,0.62,1.0]}
  ]
}*/
void main() {
  float side = min(RENDERSIZE.x, RENDERSIZE.y);
  vec2 p = (isf_FragNormCoord - 0.5) * RENDERSIZE / side;
  float r = length(p);
  float a = atan(p.y, p.x) / 6.28318530718 + 0.5 + TIME * spin;
  float sector = fract(a * 128.0);
  float bin = (floor(fract(a) * 128.0) + 0.5) / 128.0;
  float left = clamp(IMG_NORM_PIXEL(spectrum, vec2(bin, 0.25)).r * drive, 0.0, 1.0);
  float right = clamp(IMG_NORM_PIXEL(spectrum, vec2(bin, 0.75)).r * drive, 0.0, 1.0);
  float aa = 1.5 / side;
  float gap = smoothstep(0.06, 0.20, sector) * (1.0 - smoothstep(0.80, 0.94, sector));
  float l = smoothstep(0.245-aa, 0.245+aa, r) *
            (1.0 - smoothstep(0.245+0.115*left-aa, 0.245+0.115*left+aa, r)) * gap * left;
  float rr = smoothstep(0.410-0.10*right-aa, 0.410-0.10*right+aa, r) *
             (1.0 - smoothstep(0.410-aa, 0.410+aa, r)) * gap * right;
  float guideL = exp(-abs(r-0.245) / max(aa*1.6, 0.0025));
  float guideR = exp(-abs(r-0.410) / max(aa*1.6, 0.0025));
  float faintGrid = (1.0 - smoothstep(0.012, 0.028, abs(fract(p.x * 20.0)-0.5))) +
                    (1.0 - smoothstep(0.012, 0.028, abs(fract(p.y * 20.0)-0.5)));
  float rim = 1.0 - smoothstep(0.42, 0.75, r);
  vec3 bg = vec3(0.014,0.024,0.043) + rim * vec3(0.014,0.022,0.032) +
            rim * faintGrid * vec3(0.016,0.022,0.030);
  vec3 glow = leftColour.rgb * (l * 0.94 + guideL * 0.45) +
              rightColour.rgb * (rr * 0.94 + guideR * 0.45);
  float scan = 0.92 + 0.08 * cos(gl_FragCoord.y * 3.14159265);
  gl_FragColor = vec4(clamp(bg + glow * scan, 0.0, 1.0), 1.0);
}
