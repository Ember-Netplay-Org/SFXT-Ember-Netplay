#include "battle/CheckpointImages.hxx"

#include <algorithm>
#include <utility>

namespace sfxt::battle {

CheckpointImages::CheckpointImages(const game::GameplayHash& hash, const void* image)
	: images_(kImages, SaveImage(hash, image, kByteRoom)) {
	frames_.fill(-1);
}

void CheckpointImages::Prepare() {
	for (SaveImage& image : images_) image.Reserve(true);
	frames_.fill(-1);
	largest_ = 0;
}

std::size_t CheckpointImages::Release() {
	for (SaveImage& image : images_) {
		largest_ = std::max(largest_, image.BytesKept());
		image.Release();
	}
	frames_.fill(-1);
	return std::exchange(largest_, 0);
}

game::HashPartSink& CheckpointImages::Record(int frame, std::uint32_t stream) {
	const auto same = std::find(frames_.begin(), frames_.end(), frame);
	const auto at = same != frames_.end() ? same : std::min_element(frames_.begin(), frames_.end());
	*at = frame;
	SaveImage& image = images_[static_cast<std::size_t>(at - frames_.begin())];
	largest_ = std::max(largest_, image.BytesKept());
	image.Begin(true);
	image.AddStream(stream);
	return image;
}

const SaveImage* CheckpointImages::Of(int frame) const {
	if (frame < 0) return nullptr;
	const auto at = std::find(frames_.begin(), frames_.end(), frame);
	return at == frames_.end() ? nullptr : &images_[static_cast<std::size_t>(at - frames_.begin())];
}

std::vector<ImagePart> CheckpointImages::Parts(int frame) const {
	const SaveImage* image = Of(frame);
	return image ? image->Parts() : std::vector<ImagePart>{};
}

} // namespace sfxt::battle
