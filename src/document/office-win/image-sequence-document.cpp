#include "document/office-win/image-sequence-document.hpp"
#include "document/office-win/com-helpers.hpp"

#include <wincodec.h>

namespace oos {

ImageSequenceDocument::ImageSequenceDocument(DocKind kind, std::vector<std::wstring> files, double page_w_pt,
					     double page_h_pt, std::wstring folder_to_remove, bool owns_files)
	: kind_(kind),
	  files_(std::move(files)),
	  w_pt_(page_w_pt),
	  h_pt_(page_h_pt),
	  folder_(std::move(folder_to_remove)),
	  owns_(owns_files)
{
}

ImageSequenceDocument::~ImageSequenceDocument()
{
	close();
}

OpenResult ImageSequenceDocument::open(const std::string &, const std::string &)
{
	OpenResult r;
	IWICImagingFactory *f = nullptr;
	HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
	if (FAILED(hr) || files_.empty()) {
		r.error = files_.empty() ? "No slide images were exported" : "Windows Imaging Component is not available";
		return r;
	}
	factory_ = f;
	r.ok = true;
	return r;
}

void ImageSequenceDocument::close()
{
	if (factory_) {
		static_cast<IWICImagingFactory *>(factory_)->Release();
		factory_ = nullptr;
	}
	if (owns_)
		for (const auto &f : files_)
			DeleteFileW(f.c_str());
	files_.clear();
	if (owns_ && !folder_.empty()) {
		RemoveDirectoryW(folder_.c_str());
		folder_.clear();
	}
}

bool ImageSequenceDocument::page_size(int index, double &width_pt, double &height_pt) const
{
	if (index < 0 || index >= (int)files_.size())
		return false;
	width_pt = w_pt_;
	height_pt = h_pt_;
	return true;
}

template<typename T> static void release(T *&p)
{
	if (p)
		p->Release();
	p = nullptr;
}

bool ImageSequenceDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
{
	if (!factory_ || index < 0 || index >= (int)files_.size() || width == 0 || height == 0)
		return false;
	auto *factory = static_cast<IWICImagingFactory *>(factory_);

	IWICBitmapDecoder *decoder = nullptr;
	IWICBitmapFrameDecode *frame = nullptr;
	IWICBitmapScaler *scaler = nullptr;
	IWICFormatConverter *converter = nullptr;

	HRESULT hr = factory->CreateDecoderFromFilename(files_[index].c_str(), nullptr, GENERIC_READ,
							WICDecodeMetadataCacheOnDemand, &decoder);
	if (SUCCEEDED(hr))
		hr = decoder->GetFrame(0, &frame);
	if (SUCCEEDED(hr))
		hr = factory->CreateBitmapScaler(&scaler);
	if (SUCCEEDED(hr))
		hr = scaler->Initialize(frame, width, height, WICBitmapInterpolationModeFant);
	if (SUCCEEDED(hr))
		hr = factory->CreateFormatConverter(&converter);
	if (SUCCEEDED(hr))
		hr = converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
					   WICBitmapPaletteTypeCustom);
	if (SUCCEEDED(hr)) {
		out.width = width;
		out.height = height;
		out.bgra.assign((size_t)width * height * 4, 0);
		hr = converter->CopyPixels(nullptr, width * 4, (UINT)out.bgra.size(), out.bgra.data());
	}

	release(converter);
	release(scaler);
	release(frame);
	release(decoder);
	return SUCCEEDED(hr);
}

} // namespace oos
