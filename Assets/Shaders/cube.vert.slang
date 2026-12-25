struct VertexInput
{
	[[vk::location(0)]] float3 position;
	[[vk::location(1)]] float3 color;
	[[vk::location(2)]] float3 normal;
};

struct VertexOutput
{
	float4 position : SV_Position;
	[[vk::location(0)]] float3 color;
	[[vk::location(1)]] float3 worldPosition;
	[[vk::location(2)]] float3 worldNormal;
};

struct TransformData
{
	column_major float4x4 mvp;
	column_major float4x4 model;
};

[[vk::push_constant]] ConstantBuffer<TransformData> transform;

VertexOutput vertexMain(VertexInput input)
{
	VertexOutput output;
	const float4 worldPosition = mul(transform.model, float4(input.position, 1.0));
	// Wtf is that???
	const float3 column0 = float3(transform.model[0][0], transform.model[1][0], transform.model[2][0]);
	const float3 column1 = float3(transform.model[0][1], transform.model[1][1], transform.model[2][1]);
	const float3 column2 = float3(transform.model[0][2], transform.model[1][2], transform.model[2][2]);
	const float3 cofactor0 = cross(column1, column2);
	const float3 cofactor1 = cross(column2, column0);
	const float3 cofactor2 = cross(column0, column1);
	const float orientation = dot(column0, cofactor0) < 0.0 ? -1.0 : 1.0;
	const float3 worldNormal = orientation * (cofactor0 * input.normal.x + cofactor1 * input.normal.y + cofactor2 * input.normal.z);
	output.position = mul(transform.mvp, float4(input.position, 1.0));
	output.color = input.color;
	output.worldPosition = worldPosition.xyz;
	output.worldNormal = normalize(worldNormal);
	return output;
}
