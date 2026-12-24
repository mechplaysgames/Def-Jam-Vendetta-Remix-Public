#version 330
// The launcher's arena: four pictures of the same room, one per group of lights, added together with live strengths.
in vec2 fragTexCoord;
out vec4 finalColor;

uniform sampler2D texture0;  // house: moonlight and the street lamp
uniform sampler2D texRing;   // the white light over the ring
uniform sampler2D texRed;    // the red wash
uniform sampler2D texGold;   // the 24 lamps, all lit
uniform sampler2D texPoster; // the poster, or the player's own cover picture
uniform vec4 lights;         // strengths: house, ring, red, gold
uniform vec4 view;           // the part of the picture shown: left, top, width, height
uniform vec3 toPoster0, toPoster1, toPoster2; // picture place -> poster place
uniform vec4 posterCut;      // the part of the poster picture used: left, top, width, height
uniform float shade;         // how dark the left side is, for the menu
uniform float shadeWidth;    // how far that reaches, 0 to 1
uniform float flash;         // the moment Play is pressed
uniform float fade;          // 1: shown, 0: black
uniform float time;

vec3 light(sampler2D t, vec2 p) { return pow(texture(t, p).rgb, vec3(2.2)) * 4.0; }

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

float smoothNoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}

void main()
{
    vec2 p = view.xy + fragTexCoord * view.zw;
    vec3 c = light(texture0, p) * lights.x + light(texRing, p) * lights.y + light(texRed, p) * lights.z + light(texGold, p) * lights.w;

    // the poster was rendered as plain cloth, so what is there now is the light that falls on it
    vec3 q = vec3(dot(toPoster0, vec3(p, 1.0)), dot(toPoster1, vec3(p, 1.0)), dot(toPoster2, vec3(p, 1.0)));
    vec2 at = q.xy / q.z;
    vec2 edge = fwidth(at);
    vec2 in2 = smoothstep(vec2(0.0), edge, at) * smoothstep(vec2(0.0), edge, 1.0 - at);
    vec3 paper = pow(textureGrad(texPoster, posterCut.xy + at * posterCut.zw, dFdx(at) * posterCut.zw, dFdy(at) * posterCut.zw).rgb, vec3(2.2));
    // its print is old: faded, and rubbed off in places, most of all along the creases and the edges
    float crease = min(abs(at.x - 0.5) * 0.71, min(abs(at.y - 0.33), abs(at.y - 0.66)));
    float rim = min(min(at.x, 1.0 - at.x) * 0.71, min(at.y, 1.0 - at.y));
    float rub = smoothNoise(at * vec2(9.0, 13.0)) * 0.5 + smoothNoise(at * vec2(27.0, 38.0)) * 0.3 + smoothNoise(at * vec2(61.0, 85.0)) * 0.2;
    float worn = smoothstep(0.62, 0.95, rub + 0.16 * exp(-crease * 90.0) + 0.24 * exp(-rim * 45.0));
    paper = mix(paper * 0.94 + 0.012, vec3(0.42, 0.38, 0.32), worn * 0.4);
    c = mix(c, c * paper * 1.25, in2.x * in2.y);

    // smoke in the light over the ring
    float smoke = smoothNoise(p * vec2(5.0, 7.0) + vec2(time * 0.05, time * 0.02)) * 0.6 + smoothNoise(p * vec2(13.0, 17.0) - vec2(time * 0.07, 0.0)) * 0.4;
    float cone = smoothstep(0.17 + (p.y - 0.2) * 0.42, 0.0, abs(p.x - 0.575)) * smoothstep(0.16, 0.34, p.y) * smoothstep(0.86, 0.60, p.y);
    c += vec3(1.0, 0.90, 0.78) * cone * (0.35 + smoke) * 0.055 * lights.y;
    c += vec3(1.0, 0.10, 0.06) * smoothstep(0.75, 0.45, p.y) * smoothstep(0.1, 0.5, p.y) * smoke * 0.02 * lights.z;

    c += c * flash * 1.6 + vec3(1.0, 0.16, 0.08) * flash * 0.10;

    vec2 v = fragTexCoord - 0.5;
    c *= 1.0 - dot(v, v) * 0.75;
    c *= mix(1.0, smoothstep(0.0, 1.0, (fragTexCoord.x - shadeWidth * 0.55) / max(0.05, shadeWidth * 0.60)), shade);
    c *= 1.0 - 0.75 * smoothstep(0.90, 1.0, fragTexCoord.y);

    c = clamp(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0);
    c = pow(c, vec3(1.0 / 2.2));
    c += (hash(gl_FragCoord.xy + fract(time) * 61.0) - 0.5) / 90.0; // film grain; hides banding in the dark
    finalColor = vec4(c * fade, 1.0);
}
