// The top-level QName class (E4X): a name with its namespace URI. toString: "uri::localName", or
// localName alone when the URI is empty.
package
{
	public final class QName
	{
		public var uri:String;
		public var localName:String;

		// new QName(name) and new QName(uri, name) are told apart by the count, not by an undefined name: new
		// QName("u", undefined) is the URI "u" and the name "" (E4X 13.3.2), not the name "u" (audit NK7)
		public function QName(...args)
		{
			var a:* = args.length > 0 ? args[0] : undefined;
			var b:* = args.length > 1 ? args[1] : undefined;
			if (args.length < 2) {
				var q:QName = a as QName;
				uri = q != null ? q.uri : "";
				localName = q != null ? q.localName : (a == null ? "" : String(a));
			} else {
				localName = b is QName ? QName(b).localName : b === undefined ? "" : String(b);
				// an undefined URI is the default namespace (""; "*" any), null is any namespace
				if (a === undefined)
					uri = localName == "*" ? null : "";
				else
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
