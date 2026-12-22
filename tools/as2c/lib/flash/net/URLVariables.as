// flash.net.URLVariables: a dynamic object of name = value pairs, written as
// "a=1&b=x%20y" (encodeURIComponent of the values, Flash's order: as added). A text to read is pairs and nothing else: an empty
// one, a "&" too many or a part without "=" is Error #2101.
package flash.net
{
	public dynamic class URLVariables
	{
		public function URLVariables(source:String = null)
		{
			if (source != null)
				decode(source);
		}

		public function decode(source:String):void
		{
			var pairs:Array = source.split("&");
			for (var i:int = 0; i < pairs.length; i++) {
				var pair:String = pairs[i];
				var eq:int = pair.indexOf("=");
				if (eq < 0)
					throw new Error("Error #2101: The String passed to URLVariables.decode() must be a URL-encoded query string containing name/value pairs.", 2101);
				var name:String = text(pair.substring(0, eq));
				var value:String = text(pair.substring(eq + 1));
				var old:* = this[name];
				if (old === undefined)
					this[name] = value;
				else if (old is Array)
					(old as Array).push(value);
				else
					this[name] = [old, value];
			}
		}

		// %XX as UTF-8 (unescape read each byte as a character: %C3%BC was "Ã¼"; audit, T_AuditLib). A "%" that is no such code
		// stays as it is ("100%"): decodeURIComponent throws an error at one
		private static function text(value:String):String
		{
			value = value.split("+").join(" ");
			var part:Array = value.split("%");
			for (var i:int = 1; i < part.length; i++)
				part[i] = (isHex(part[i], 0) && isHex(part[i], 1) ? "%" : "%25") + part[i];
			value = part.join("");
			try {
				return decodeURIComponent(value);
			} catch (e:Error) {
				// bytes that are no UTF-8
			}
			return unescape(value);
		}

		private static function isHex(value:String, at:int):Boolean
		{
			return at < value.length && "0123456789abcdefABCDEF".indexOf(value.charAt(at)) >= 0;
		}

		public function toString():String
		{
			var out:Array = [];
			for (var k:String in this) {
				var v:* = this[k];
				if (v is Array) {
					for (var i:int = 0; i < (v as Array).length; i++)
						out.push(encodeURIComponent(k) + "=" + encodeURIComponent(String(v[i])));
				} else
					out.push(encodeURIComponent(k) + "=" + encodeURIComponent(String(v)));
			}
			return out.join("&");
		}
	}
}
