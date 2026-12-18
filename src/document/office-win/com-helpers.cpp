#include "document/office-win/com-helpers.hpp"

#include <cstdio>

namespace oos::com {

std::wstring widen(const std::string &utf8)
{
	if (utf8.empty())
		return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), w.data(), n);
	return w;
}

std::string narrow(const std::wstring &wide)
{
	if (wide.empty())
		return {};
	int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), nullptr, 0, nullptr, nullptr);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), s.data(), n, nullptr, nullptr);
	return s;
}

Var Var::boolean(bool b)
{
	Var v;
	v.v_.vt = VT_BOOL;
	v.v_.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
	return v;
}

Var Var::i4(long n)
{
	Var v;
	v.v_.vt = VT_I4;
	v.v_.lVal = n;
	return v;
}

Var Var::str(const std::wstring &s)
{
	Var v;
	v.v_.vt = VT_BSTR;
	v.v_.bstrVal = SysAllocStringLen(s.data(), (UINT)s.size());
	return v;
}

long Var::as_long() const
{
	VARIANT tmp;
	VariantInit(&tmp);
	long out = 0;
	if (SUCCEEDED(VariantChangeType(&tmp, const_cast<VARIANT *>(&v_), 0, VT_I4)))
		out = tmp.lVal;
	VariantClear(&tmp);
	return out;
}

bool Var::as_bool() const
{
	return as_long() != 0;
}

std::string Result::message() const
{
	if (!error.empty())
		return narrow(error);
	char buf[64];
	snprintf(buf, sizeof(buf), "COM error 0x%08lX", (unsigned long)hr);
	return buf;
}

static Result invoke(IDispatch *obj, WORD flags, const wchar_t *name, NamedArgs &args, Var *result)
{
	Result r;
	if (!obj) {
		r.hr = E_POINTER;
		r.error = L"Office object is not available";
		return r;
	}

	// One GetIDsOfNames call resolves the member and its argument names.
	std::vector<LPOLESTR> names;
	names.push_back(const_cast<LPOLESTR>(name));
	if (!(flags & DISPATCH_PROPERTYPUT))
		for (auto &a : args)
			names.push_back(const_cast<LPOLESTR>(a.first));
	std::vector<DISPID> ids(names.size());
	r.hr = obj->GetIDsOfNames(IID_NULL, names.data(), (UINT)names.size(), LOCALE_USER_DEFAULT, ids.data());
	if (FAILED(r.hr)) {
		r.error = L"Office does not know '" + std::wstring(name) + L"'";
		return r;
	}

	std::vector<VARIANT> values;
	std::vector<DISPID> named;
	for (size_t i = 0; i < args.size(); ++i) {
		values.push_back(*args[i].second.get()); // shallow copy; Var keeps ownership
		named.push_back((flags & DISPATCH_PROPERTYPUT) ? DISPID_PROPERTYPUT : ids[i + 1]);
	}

	DISPPARAMS dp = {};
	dp.cArgs = (UINT)values.size();
	dp.rgvarg = values.empty() ? nullptr : values.data();
	dp.cNamedArgs = (UINT)named.size();
	dp.rgdispidNamedArgs = named.empty() ? nullptr : named.data();

	EXCEPINFO ex = {};
	r.hr = obj->Invoke(ids[0], IID_NULL, LOCALE_USER_DEFAULT, flags, &dp, result ? result->get() : nullptr, &ex,
			   nullptr);
	if (r.hr == DISP_E_EXCEPTION) {
		if (ex.pfnDeferredFillIn)
			ex.pfnDeferredFillIn(&ex);
		if (ex.bstrDescription)
			r.error = ex.bstrDescription;
		if (ex.scode)
			r.hr = ex.scode;
	}
	SysFreeString(ex.bstrSource);
	SysFreeString(ex.bstrDescription);
	SysFreeString(ex.bstrHelpFile);
	return r;
}

Result call(IDispatch *obj, const wchar_t *method, NamedArgs args, Var *result)
{
	return invoke(obj, DISPATCH_METHOD, method, args, result);
}

Result get(IDispatch *obj, const wchar_t *prop, Var &result)
{
	NamedArgs none;
	return invoke(obj, DISPATCH_PROPERTYGET, prop, none, &result);
}

Result put(IDispatch *obj, const wchar_t *prop, Var value)
{
	NamedArgs args;
	args.emplace_back(L"", std::move(value));
	return invoke(obj, DISPATCH_PROPERTYPUT, prop, args, nullptr);
}

Disp get_object(IDispatch *obj, const wchar_t *prop, Result *res)
{
	Var v;
	Result r = get(obj, prop, v);
	if (res)
		*res = r;
	if (!r.ok() || v.ref().vt != VT_DISPATCH || !v.ref().pdispVal)
		return Disp();
	IDispatch *d = v.ref().pdispVal;
	d->AddRef();
	return Disp(d);
}

// ---------------------------------------------------------------------------

namespace {
class RetryFilter final : public IMessageFilter {
public:
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **out) override
	{
		if (riid == IID_IUnknown || riid == IID_IMessageFilter) {
			*out = static_cast<IMessageFilter *>(this);
			AddRef();
			return S_OK;
		}
		*out = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs_); }
	ULONG STDMETHODCALLTYPE Release() override
	{
		ULONG n = InterlockedDecrement(&refs_);
		if (n == 0)
			delete this;
		return n;
	}
	DWORD STDMETHODCALLTYPE HandleInComingCall(DWORD, HTASK, DWORD, LPINTERFACEINFO) override
	{
		return SERVERCALL_ISHANDLED;
	}
	DWORD STDMETHODCALLTYPE RetryRejectedCall(HTASK, DWORD elapsed_ms, DWORD reject_type) override
	{
		// Office is busy (e.g. still starting): retry every 250 ms for 60 s.
		if (reject_type == SERVERCALL_RETRYLATER && elapsed_ms < 60000)
			return 250;
		return (DWORD)-1;
	}
	DWORD STDMETHODCALLTYPE MessagePending(HTASK, DWORD, DWORD) override { return PENDINGMSG_WAITDEFPROCESS; }

private:
	LONG refs_ = 1;
};
} // namespace

ScopedMessageFilter::ScopedMessageFilter()
{
	filter_ = new RetryFilter();
	if (FAILED(CoRegisterMessageFilter(filter_, &previous_))) {
		filter_->Release();
		filter_ = nullptr;
	}
}

ScopedMessageFilter::~ScopedMessageFilter()
{
	if (filter_) {
		IMessageFilter *ours = nullptr;
		CoRegisterMessageFilter(previous_, &ours);
		if (ours)
			ours->Release();
		if (previous_)
			previous_->Release();
		filter_->Release();
	}
}

} // namespace oos::com
