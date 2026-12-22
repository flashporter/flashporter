package
{
	// the top-level function's signature in Flash (avmplus actionscript.lang.as: s:String="undefined"); a
	// null String (from undefined or null: coerce_s) is read as "null" (Toplevel::escape: if (!in) in =
	// core->knull; T_UriNull)
	public function escape(s:String = "undefined"):String
	{
		return URICodec.escape(s == null ? "null" : s);
	}
}
