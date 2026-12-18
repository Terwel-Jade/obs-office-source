// Minimal late-bound IDispatch helpers for driving Office over COM.
// Windows only. All calls must happen on the thread that created the objects
// (the source's worker thread, a COM STA).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>

#include <string>
#include <utility>
#include <vector>

namespace oos::com {

std::wstring widen(const std::string &utf8);
std::string narrow(const std::wstring &wide);

// Owning VARIANT.
class Var {
public:
	Var() { VariantInit(&v_); }
	Var(const Var &) = delete;
	Var &operator=(const Var &) = delete;
	Var(Var &&o) noexcept : v_(o.v_) { VariantInit(&o.v_); }
	~Var() { VariantClear(&v_); }

	static Var boolean(bool b);
	static Var i4(long n);
	static Var str(const std::wstring &s);

	VARIANT *get() { return &v_; }
	const VARIANT &ref() const { return v_; }
	IDispatch *dispatch() const { return v_.vt == VT_DISPATCH ? v_.pdispVal : nullptr; }
	long as_long() const;
	bool as_bool() const;

private:
	VARIANT v_;
};

// Owning IDispatch pointer.
class Disp {
public:
	Disp() = default;
	explicit Disp(IDispatch *p) : p_(p) {} // takes ownership
	Disp(const Disp &) = delete;
	Disp &operator=(const Disp &) = delete;
	Disp(Disp &&o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
	Disp &operator=(Disp &&o) noexcept
	{
		reset();
		p_ = std::exchange(o.p_, nullptr);
		return *this;
	}
	~Disp() { reset(); }

	void reset()
	{
		if (p_)
			p_->Release();
		p_ = nullptr;
	}
	IDispatch *get() const { return p_; }
	explicit operator bool() const { return p_ != nullptr; }

private:
	IDispatch *p_ = nullptr;
};

using NamedArgs = std::vector<std::pair<const wchar_t *, Var>>;

struct Result {
	HRESULT hr = S_OK;
	std::wstring error; // Office's own error text when it raised one
	bool ok() const { return SUCCEEDED(hr); }
	std::string message() const;
};

// Method call with named arguments; result may be nullptr.
Result call(IDispatch *obj, const wchar_t *method, NamedArgs args = {}, Var *result = nullptr);
Result get(IDispatch *obj, const wchar_t *prop, Var &result);
Result put(IDispatch *obj, const wchar_t *prop, Var value);
// Convenience: get a property that is itself an object.
Disp get_object(IDispatch *obj, const wchar_t *prop, Result *res = nullptr);

// Retries calls Office rejects while busy (RPC_E_CALL_REJECTED) instead of
// failing at once. Install on the worker thread for its lifetime.
class ScopedMessageFilter {
public:
	ScopedMessageFilter();
	~ScopedMessageFilter();

private:
	IMessageFilter *previous_ = nullptr;
	IMessageFilter *filter_ = nullptr;
};

} // namespace oos::com
