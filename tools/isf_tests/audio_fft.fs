/*{
  "ISFVSN":"2",
  "DESCRIPTION":"Deckboy's original stereo FFT binding and row-order test",
  "INPUTS":[{"NAME":"spectrum","TYPE":"audioFFT","MAX":16}]
}*/
void main() {
  vec2 size = IMG_SIZE(spectrum);
  float x = floor(isf_FragNormCoord.x * size.x);
  float channel = floor(isf_FragNormCoord.y * size.y);
  gl_FragColor = IMG_PIXEL(spectrum, vec2(x + 0.5, channel + 0.5));
}
