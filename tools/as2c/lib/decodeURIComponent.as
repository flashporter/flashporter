package
{
	// the top-level function's signature in Flash (avmplus actionscript.lang.as: uri:String="undefined"); a
	// null String (from undefined or null: coerce_s) is read as "null" (Toplevel::decodeURIComponent: if (!uri)
	// uri = core->knull; T_UriNull)
	public function decodeURIComponent(uri:String = "undefined"):String
	{
		return URICodec.decode(uri == null ? "null" : uri, "");
	}
}
