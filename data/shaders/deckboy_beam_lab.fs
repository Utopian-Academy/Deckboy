/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A virtual raster with independent horizontal and vertical deflection, twist, scanning, glow and two colours. Set speed to zero to hold the field.",
  "CREDIT": "Deckboy (GPL-3.0-or-later)",
  "CATEGORIES": ["Generator"],
  "INPUTS": [
    {"NAME":"coilX","TYPE":"float","DEFAULT":0.42,"MIN":-1.0,"MAX":1.0,"LABEL":"offset X"},
    {"NAME":"coilY","TYPE":"float","DEFAULT":0.26,"MIN":-1.0,"MAX":1.0,"LABEL":"offset Y"},
    {"NAME":"twist","TYPE":"float","DEFAULT":0.3,"MIN":-1.0,"MAX":1.0,"LABEL":"twist"},
    {"NAME":"speed","TYPE":"float","DEFAULT":0.125,"MIN":-1.0,"MAX":1.0,"LABEL":"speed"},
    {"NAME":"scanlines","TYPE":"float","DEFAULT":96.0,"MIN":8.0,"MAX":480.0,"LABEL":"scanlines"},
    {"NAME":"glow","TYPE":"float","DEFAULT":0.35,"MIN":0.0,"MAX":1.0,"LABEL":"glow"},
    {"NAME":"colourOne","TYPE":"color","DEFAULT":[0.06,0.95,0.75,1.0],"LABEL":"colour one"},
    {"NAME":"colourTwo","TYPE":"color","DEFAULT":[1.0,0.19,0.45,1.0],"LABEL":"colour two"},
    {"NAME":"grid","TYPE":"bool","DEFAULT":true,"LABEL":"grid"}
  ]
}*/

// A virtual raster with three independent deflection coils. Signed speed is
// the slow relative oscillator slip in cycles/sec; zero holds the scan field.
// This is an analytic picture generator, not an analogue signal decoder or
// an audio-rate clock. There is no history, feedback surface or sample loop.
const float TAU = 6.28318530718;
void main() {
    vec2 uv = isf_FragNormCoord;
    vec2 px = 1.0 / max(RENDERSIZE, vec2(1.0));

    // Continuous time within the simulated field, left to right and top to
    // bottom. Limit lines to one per two output pixels (including previews).
    float lines = max(1.0, min(floor(scanlines + 0.5), floor(RENDERSIZE.y * 0.5)));
    float row = min(lines - 1.0, floor((1.0 - uv.y) * lines));
    float scan = (row + uv.x) / lines;
    float slip = 0.0;
    if (abs(speed) > 0.000001) {
        float period = 1.0 / abs(speed);
        slip = mod(TIME, period) * speed;
    }

    // Soft inverse deflection with a bounded twist. Rotate in square-pixel
    // space, so a change of output aspect does not turn the beam into a shear.
    float angle = 0.34 * twist * sin(TAU * (scan - slip));
    float c = cos(angle), s = sin(angle);
    float aspect = RENDERSIZE.x / max(RENDERSIZE.y, 1.0);
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    vec2 q = vec2(c*p.x - s*p.y, s*p.x + c*p.y) / vec2(aspect, 1.0) + 0.5;
    q.x += 0.18 * coilX * sin(TAU * (2.0*scan + slip));
    q.y += 0.13 * coilY * sin(TAU * (3.0*scan - slip));

    // A softly blanked raster. All distances are bounded, including extreme
    // coil settings which drive the apparent beam off the active picture.
    vec2 border = min(q, 1.0 - q);
    float blank = smoothstep(0.0, max(0.012, px.x*1.5), border.x)
                * smoothstep(0.0, max(0.012, px.y*1.5), border.y);
    vec2 src = clamp(q, 0.0, 1.0);
    vec2 v = (src - 0.5) * vec2(aspect, 1.0);
    float wave = 0.5 + 0.5 * cos(TAU * (src.x*2.5 + src.y*1.5));
    vec3 tint = mix(colourOne.rgb, colourTwo.rgb, wave);

    // Three concentric phosphor contours, with broad visible tails. Their
    // apparent bends come from the same raster map, not a separate animation.
    float d = abs(fract(length(v)*4.2 + 0.5) - 0.5);
    float aa = min(0.20, 4.2*max(px.y, px.x*aspect));
    float core = 1.0 - smoothstep(0.04, 0.08+aa, d);
    float halo = 1.0 - smoothstep(0.08, 0.43, d);
    float gridLight = 0.0;
    if (grid) {
        vec2 g = abs(fract(src * vec2(8.0, 6.0) + 0.5) - 0.5);
        gridLight = max(1.0-smoothstep(0.022, 0.022+max(0.025,px.x*8.0),g.x),
                        1.0-smoothstep(0.022, 0.022+max(0.025,px.y*6.0),g.y));
    }
    float line = 0.68 + 0.32 * (0.5 - 0.5*cos(TAU * src.y * lines));
    float signal = 0.10 + 0.13*wave + 0.60*core + 0.22*glow*halo + 0.16*gridLight;
    vec3 picture = blank * line * (tint * signal + 0.12*core);
    gl_FragColor = vec4(clamp(picture, 0.0, 1.0), 1.0);
}
