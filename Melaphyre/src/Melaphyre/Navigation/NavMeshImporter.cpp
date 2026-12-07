#include "mppch.h"
#include "NavMeshImporter.h"

#include "Melaphyre/Navigation/NavMeshData.h"

namespace Melaphyre {

	Result<Ref<Asset>> NavMeshImporter::Import(ImportContext& context) const
	{
		Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
		if (bytes.IsError())
			return Error(bytes.GetError());
		Result<Ref<NavMeshData>> data = NavMeshData::Deserialize(bytes->GetSpan());
		if (data.IsError())
			return Error(data.GetError());
		return std::static_pointer_cast<Asset>(*data);
	}

}
