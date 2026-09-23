$input a_position, a_normal, a_texcoord0, a_color0
$output v_color0, v_normal, v_texcoord0, v_view

#include <bgfx_shader.sh>

void main()
{
	gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
	v_normal = normalize(mul(u_modelView, vec4(a_normal, 0.0)).xyz);
	v_view = -mul(u_modelView, vec4(a_position, 1.0)).xyz;
	v_texcoord0 = a_texcoord0;
	v_color0 = a_color0;
}
