$input v_normal, v_texcoord0, v_view

#include <bgfx_shader.sh>

SAMPLER2D(s_diffuse, 0);

uniform vec4 u_lightDir;
uniform vec4 u_lightColor;

void main()
{
	vec4 texColor = texture2D(s_diffuse, v_texcoord0);
	vec3 N = normalize(v_normal);
	float wrapDiff = max(0.0, N.y * 0.15 + 0.85);
	vec3 finalColor = texColor.rgb * wrapDiff;

	gl_FragColor = vec4(finalColor, texColor.a);
}
