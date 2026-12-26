/*{
  "ISFVSN":"2",
  "DESCRIPTION":"Deckboy's original mixed immutable and audioFFT sampler test",
  "INPUTS":[{"NAME":"spectrum","TYPE":"audioFFT","MAX":16}],
  "IMPORTED":{"still":{"PATH":"imported_sentinel.png"}}
}*/
void main() {
  if (isf_FragNormCoord.y < 0.5) {
    gl_FragColor = IMG_NORM_PIXEL(still, vec2(0.5));
  } else {
    gl_FragColor = IMG_PIXEL(spectrum, vec2(floor(isf_FragNormCoord.x * 16.0) + 0.5, 0.5));
  }
}
