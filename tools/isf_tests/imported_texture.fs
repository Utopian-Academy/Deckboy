/*{
  "DESCRIPTION": "Local imported image sampler orientation and sizing check",
  "CREDIT": "Deckboy Contributors",
  "IMPORTED": { "plate": { "PATH": "imported_texture.png" }, "sentinel": { "PATH": "imported_sentinel.png" } }
}*/
void main() {
  vec2 size = IMG_SIZE(plate);
  if (size != vec2(3.0, 2.0) || IMG_SIZE(sentinel) != vec2(1.0) ||
      distance(IMG_NORM_PIXEL(sentinel, vec2(0.5)), vec4(17.0, 79.0, 203.0, 255.0) / 255.0) > 0.01) {
    gl_FragColor = vec4(1.0, 1.0, 1.0, 1.0);
    return;
  }
  vec2 centre = floor(isf_FragNormCoord * size) + 0.5;
  vec4 a = IMG_PIXEL(plate, centre);
  vec4 b = IMG_NORM_PIXEL(plate, centre / size);
  // Verify both pixel coordinate helpers agree and that the GPU sampled the
  // original half-transparent magenta rather than stripping alpha on upload.
  if (distance(a, b) > 0.01 || (centre.x == 1.5 && centre.y == 0.5 && abs(a.a - 128.0 / 255.0) > 0.01)) {
    gl_FragColor = vec4(1.0, 1.0, 1.0, 1.0);
  } else {
    gl_FragColor = vec4(a.rgb, 1.0);
  }
}
