#include "mppch.h"
#include "GltfAccessors.h"

#include <cgltf.h>

namespace Melaphyre {

	namespace {

		bool IsUnsignedIndexType(cgltf_component_type type)
		{
			return type == cgltf_component_type_r_8u || type == cgltf_component_type_r_16u || type == cgltf_component_type_r_32u;
		}

		void ClampSignedNormalized(cgltf_component_type type, bool normalized, std::vector<float>& values)
		{
			if (!normalized || (type != cgltf_component_type_r_8 && type != cgltf_component_type_r_16))
				return;
			for (float& value : values)
				value = std::max(value, -1.0f);
		}

		// The sparse indices: unsigned, strictly increasing, below the accessor's count.
		Result<std::vector<uint32_t>> ReadSparseIndices(const cgltf_accessor& accessor)
		{
			const cgltf_accessor_sparse& sparse = accessor.sparse;
			if (!IsUnsignedIndexType(sparse.indices_component_type))
				return Error("sparse indices must be unsigned integers");
			if (!sparse.indices_buffer_view || !sparse.values_buffer_view)
				return Error("sparse data has no buffer view");
			if (sparse.count == 0 || sparse.count > accessor.count)
				return Error("sparse count {} is invalid for {} elements", sparse.count, accessor.count);

			cgltf_accessor indices = {};
			indices.component_type = sparse.indices_component_type;
			indices.type = cgltf_type_scalar;
			indices.buffer_view = sparse.indices_buffer_view;
			indices.offset = sparse.indices_byte_offset;
			indices.count = sparse.count;
			indices.stride = cgltf_component_size(sparse.indices_component_type);

			std::vector<uint32_t> result(sparse.count);
			if (cgltf_accessor_unpack_indices(&indices, result.data(), sizeof(uint32_t), sparse.count) != sparse.count)
				return Error("failed to read the sparse indices");
			for (size_t i = 0; i < result.size(); i++)
			{
				if (result[i] >= accessor.count || (i > 0 && result[i] <= result[i - 1]))
					return Error("sparse index {} is out of range or out of order", result[i]);
			}
			return result;
		}

		// A copy of the accessor that reads the tightly packed sparse values.
		cgltf_accessor MakeSparseValuesAccessor(const cgltf_accessor& accessor)
		{
			cgltf_accessor values = {};
			values.component_type = accessor.component_type;
			values.normalized = accessor.normalized;
			values.type = accessor.type;
			values.buffer_view = accessor.sparse.values_buffer_view;
			values.offset = accessor.sparse.values_byte_offset;
			values.count = accessor.sparse.count;
			values.stride = cgltf_calc_size(accessor.type, accessor.component_type);
			return values;
		}

	}

	Result<std::vector<float>> GltfAccessors::UnpackFloats(const cgltf_accessor& accessor, uint32_t expectedComponents)
	{
		const cgltf_size components = cgltf_num_components(accessor.type);
		if (components != expectedComponents)
			return Error("{} components per element, expected {}", components, expectedComponents);
		if (accessor.count > MaxElements || accessor.count * components > MaxValues)
			return Error("{} elements exceed the limit of {} elements and {} values", accessor.count, MaxElements, MaxValues);
		if (accessor.component_type == cgltf_component_type_invalid || accessor.component_type >= cgltf_component_type_max_enum)
			return Error("invalid component type");
		if (Result<void> aligned = CheckAlignment(accessor); aligned.IsError())
			return Error(aligned.GetError());

		// Without a buffer view the base values are zeros.
		std::vector<float> out(accessor.count * components, 0.0f);
		if (accessor.buffer_view && !out.empty())
		{
			cgltf_accessor dense = accessor; // a shallow copy of a C struct; never freed
			dense.is_sparse = 0;
			if (cgltf_accessor_unpack_floats(&dense, out.data(), out.size()) != out.size())
				return Error("failed to read the data (missing buffer?)");
		}
		ClampSignedNormalized(accessor.component_type, accessor.normalized, out);

		if (!accessor.is_sparse)
			return out;

		Result<std::vector<uint32_t>> indices = ReadSparseIndices(accessor);
		if (indices.IsError())
			return Error(indices.GetError());

		const cgltf_accessor values = MakeSparseValuesAccessor(accessor);
		std::vector<float> sparseValues(accessor.sparse.count * components);
		if (cgltf_accessor_unpack_floats(&values, sparseValues.data(), sparseValues.size()) != sparseValues.size())
			return Error("failed to read the sparse values");
		ClampSignedNormalized(accessor.component_type, accessor.normalized, sparseValues);

		for (size_t i = 0; i < indices->size(); i++)
			std::copy_n(&sparseValues[i * components], components, &out[(*indices)[i] * components]);
		return out;
	}

	Result<std::vector<uint32_t>> GltfAccessors::UnpackIndices(const cgltf_accessor& accessor)
	{
		if (accessor.type != cgltf_type_scalar || !IsUnsignedIndexType(accessor.component_type))
			return Error("indices must be scalar unsigned integers");
		if (accessor.count > MaxIndices)
			return Error("{} indices exceed the limit of {}", accessor.count, MaxIndices);
		if (Result<void> aligned = CheckAlignment(accessor); aligned.IsError())
			return Error(aligned.GetError());

		std::vector<uint32_t> out(accessor.count, 0);
		if (accessor.buffer_view && !out.empty())
		{
			cgltf_accessor dense = accessor;
			dense.is_sparse = 0;
			if (cgltf_accessor_unpack_indices(&dense, out.data(), sizeof(uint32_t), out.size()) != out.size())
				return Error("failed to read the indices (missing buffer?)");
		}
		if (!accessor.is_sparse)
			return out;

		Result<std::vector<uint32_t>> sparseIndices = ReadSparseIndices(accessor);
		if (sparseIndices.IsError())
			return Error(sparseIndices.GetError());
		const cgltf_accessor values = MakeSparseValuesAccessor(accessor);
		std::vector<uint32_t> sparseValues(accessor.sparse.count);
		if (cgltf_accessor_unpack_indices(&values, sparseValues.data(), sizeof(uint32_t), sparseValues.size()) != sparseValues.size())
			return Error("failed to read the sparse values");
		for (size_t i = 0; i < sparseIndices->size(); i++)
			out[(*sparseIndices)[i]] = sparseValues[i];
		return out;
	}

	Result<void> GltfAccessors::CheckAlignment(const cgltf_accessor& accessor)
	{
		const cgltf_size componentSize = cgltf_component_size(accessor.component_type);
		if (componentSize == 0)
			return Error("invalid component type");
		if (accessor.buffer_view)
		{
			if ((accessor.buffer_view->offset + accessor.offset) % componentSize != 0)
				return Error("the data is not aligned to its {}-byte components", componentSize);
			if (accessor.stride % componentSize != 0)
				return Error("the stride {} is not a multiple of the {}-byte components", accessor.stride, componentSize);
		}
		if (accessor.is_sparse)
		{
			const cgltf_accessor_sparse& sparse = accessor.sparse;
			const cgltf_size indexSize = cgltf_component_size(sparse.indices_component_type);
			if (indexSize == 0 || (sparse.indices_buffer_view && (sparse.indices_buffer_view->offset + sparse.indices_byte_offset) % indexSize != 0))
				return Error("the sparse indices are not aligned");
			if (sparse.values_buffer_view && (sparse.values_buffer_view->offset + sparse.values_byte_offset) % componentSize != 0)
				return Error("the sparse values are not aligned");
		}
		return {};
	}

}
