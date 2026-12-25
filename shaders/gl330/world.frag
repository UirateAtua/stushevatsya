#version 330
in vec2 fragTexCoord;
noperspective in vec2 fragTexCoordAffine;
in vec3 fragWorldPos;
in vec3 fragNormal;
in vec4 fragColor;

uniform sampler2D texture0;
uniform vec3 cameraPos;
uniform vec3 flashlightDir;
uniform vec3 flashlightColor;
uniform float flashlightIntensity;
uniform float flashlightOn;
uniform float flashlightRange;
uniform float flashlightInnerCos;
uniform float flashlightOuterCos;
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;
uniform float affineAmount;
uniform vec3 tint;

out vec4 finalColor;

void main() {
    vec2 uv = mix(fragTexCoord, fragTexCoordAffine, clamp(affineAmount, 0.0, 1.0));
    vec3 albedo = texture(texture0, uv).rgb;

    // Vertex RGB is stored at half scale so baked light can reach 2x (lamps may clip).
    vec3 baked = fragColor.rgb * 2.0 * tint;
    vec3 color = albedo * baked;

    vec3 N = normalize(fragNormal);
    vec3 toCam = cameraPos - fragWorldPos;
    float dist = length(toCam);
    vec3 V = toCam / max(dist, 1e-5);

    if (flashlightOn > 0.5) {
        float cosAngle = dot(flashlightDir, -V);
        float cone = smoothstep(flashlightOuterCos, flashlightInnerCos, cosAngle);
        float window = clamp(1.0 - dist / max(flashlightRange, 1e-4), 0.0, 1.0);
        float atten = window * window / (1.0 + 0.03 * dist * dist);
        float ndotl = max(dot(N, V), 0.0);
        color += albedo * flashlightColor * (cone * atten * ndotl * flashlightIntensity);
    }

    // Radial distance fog, not view depth.
    float fog = clamp((dist - fogStart) / max(fogEnd - fogStart, 1e-4), 0.0, 1.0);
    color = mix(color, fogColor, fog);
    finalColor = vec4(color, 1.0);
}
