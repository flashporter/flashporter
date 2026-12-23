// The top-level QName class (E4X): a name with its namespace URI. toString: "uri::localName", localName
// alone when the URI is empty, and "*::localName" when it is null (new QName(null, name), any namespace) (audit YM9).
package
{
	public final class QName
	{
		public var uri:String;
		public var localName:String;
		public var attributeName:Boolean = false; // (not Flash's) the name of an attribute: Proxy.isAttribute

		// new QName(name) and new QName(uri, name) are told apart by the count, not by an undefined name: new
		// QName("u", undefined) is the URI "u" and the name "" (E4X 13.3.2), not the name "u" (audit NK7)
		public function QName(...args)
		{
			var a:* = args.length > 0 ? args[0] : undefined;
			var b:* = args.length > 1 ? args[1] : undefined;
			if (args.length < 2 || a === undefined) {
				// the name alone, or with an undefined URI (avmplus QNameClass::construct: "ns undefined same as
				// unspecified"): a QName is copied, undefined is "", null is "null", "*" is any name in any namespace
				var n:* = args.length < 2 ? a : b;
				var q:QName = n as QName;
				attributeName = q != null && q.attributeName;
				localName = q != null ? q.localName : n === undefined ? "" : String(n);
				uri = q != null ? q.uri : localName == "*" ? null : "";
			} else {
				localName = b is QName ? QName(b).localName : b === undefined ? "" : String(b);
				// null is any namespace
				uri = a === null ? null : String(a is QName ? QName(a).uri : a);
			}
		}

		public function toString():String
		{
			return uri == null ? "*::" + localName : uri == "" ? localName : uri + "::" + localName;
		}

		public function valueOf():QName { return this; }
	}
}
