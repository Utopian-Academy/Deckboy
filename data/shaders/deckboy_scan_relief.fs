/*{
  "ISFVSN":"2",
  "DESCRIPTION":"Illuminated raster traces projected over a procedural heightfield. Adjust depth, scan density, width, motion and palette.",
  "CREDIT":"Deckboy (GPL-3.0-or-later)",
  "CATEGORIES":["Generator"],
  "INPUTS":[
    {"NAME":"depth","TYPE":"float","DEFAULT":0.85,"MIN":0.0,"MAX":1.0,"LABEL":"depth"},
    {"NAME":"scanlines","TYPE":"float","DEFAULT":30.0,"MIN":8.0,"MAX":120.0,"LABEL":"scanlines"},
    {"NAME":"lineWidth","TYPE":"float","DEFAULT":0.16,"MIN":0.05,"MAX":0.30,"LABEL":"line width"},
    {"NAME":"speed","TYPE":"float","DEFAULT":0.125,"MIN":-1.0,"MAX":1.0,"LABEL":"speed"},
    {"NAME":"colourOne","TYPE":"color","DEFAULT":[0.11,0.36,0.86,1.0],"LABEL":"colour one"},
    {"NAME":"colourTwo","TYPE":"color","DEFAULT":[0.26,1.0,0.78,1.0],"LABEL":"colour two"}
  ]
}*/

// A projected heightfield made of continuous raster traces; not a UV warp.
// The demonstration's height source is procedural. The renderer treats that
// scalar exactly as it would luminance from a GPU-resident input texture.
// Maximum lift is four row pitches. Every output pixel examines six possible
// projected traces, independent of output size, scan density and cue time.
// No history, intermediate targets, recursion or CPU-generated picture.
const float TAU = 6.28318530718;
float heightAt(vec2 uv, float phase) {
    vec2 p = uv - 0.5;
    vec2 centerA = vec2(0.19*cos(TAU*phase), 0.12*sin(TAU*phase));
    vec2 centerB = -0.65*centerA + vec2(-0.19, 0.12);
    vec2 a = p-centerA, b=p-centerB;
    float peaks = 0.62*exp(-28.0*dot(a,a)) + 0.44*exp(-52.0*dot(b,b));
    float waves = 0.16*(0.5+0.5*cos(TAU*(p.x*2.0 + p.y*1.4 - phase)));
    return clamp(peaks + waves, 0.0, 1.0);
}
void main() {
    vec2 uv = isf_FragNormCoord;
    float heightPixels = max(RENDERSIZE.y, 1.0);
    float rows = max(1.0, min(floor(scanlines+0.5), floor(heightPixels/3.0)));
    float phase = 0.0;
    if (abs(speed) > 0.000001) {
        phase = mod(TIME, 1.0/abs(speed))*speed;
    }
    // Keep a physical margin around the projected surface. Top clearance is
    // four row pitches, computed exactly for the chosen scan density.
    float bottom = 0.08;
    float span = 0.84 / (1.0+4.0/rows);
    float y = (uv.y-bottom)*rows/span;
    float base = floor(y);
    float aa = min(0.13, rows/(span*heightPixels)*0.65);
    vec3 picture = vec3(0.009, 0.014, 0.023);
    // Draw high baseline rows behind low baseline rows. Overlapping traces
    // remain separate opaque strokes; their coverage is not accumulated white.
    for (int k=0; k<6; ++k) {
        float row = base + 1.0 - float(k);
        if (row < 0.0 || row >= rows) continue;
        float srcY=(row+0.5)/rows;
        // Orthographic relief with a small receding-width perspective cue;
        // the source x mapping is independent of the displacement height.
        float width=0.91-0.20*srcY;
        float srcX=(uv.x-0.5)/width+0.5;
        if (srcX < 0.0 || srcX > 1.0) continue;
        float luma=heightAt(vec2(srcX,srcY),phase);
        float ridge=row+0.5+4.0*depth*luma;
        float distanceToTrace=abs(y-ridge);
        float coverage=1.0-smoothstep(lineWidth,min(0.49,lineWidth+aa),distanceToTrace);
        float endFade=smoothstep(0.0,0.025,srcX)*smoothstep(0.0,0.025,1.0-srcX);
        vec3 trace=mix(colourOne.rgb,colourTwo.rgb,luma)*(0.60+0.40*luma);
        picture=mix(picture,trace,coverage*endFade);
    }
    gl_FragColor=vec4(clamp(picture,0.0,1.0),1.0);
}
