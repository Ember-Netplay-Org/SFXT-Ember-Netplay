#pragma once

// A Direct3D (COM) object held: released when the holder goes.

#include <unknwn.h>

#include <memory>

namespace sfxt::preview {

struct ComRelease {
	void operator()(IUnknown* object) const { object->Release(); }
};
template <class T> using Com = std::unique_ptr<T, ComRelease>;

} // namespace sfxt::preview
