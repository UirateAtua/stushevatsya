#version 330
in vec2 fragTexCoord;

out vec4 finalColor;

uniform sampler2D texture0;

void main() {
    finalColor = vec4(texture(texture0, fragTexCoord).rgb, 1.0);
}
