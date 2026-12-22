package
{
	// the top-level function's signature in Flash (avmplus actionscript.lang.as: s:String="undefined"); a
	// null String (from undefined or null: coerce_s) is read as "null" (Toplevel::unescape: if (!in) in =
	// core->knull; T_UriNull; Hack Slash Crawl called unescape(parts[1]) on a "&" piece without "=")
	public function unescape(s:String = "undefined"):String
	{
		return URICodec.unescape(s == null ? "null" : s);
	}
}
