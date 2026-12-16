// The top-level QName class (E4X): a name with its namespace URI. toString: "uri::localName", localName
// alone when the URI is empty, and "*::localName" when it is null (new QName(null, name), any namespace) (audit YM9).
package
{
	public final class QName
	{
		public var uri:String;
		public var localName:String;

		public function QName(a:* = null, b:* = undefined)
		{
			if (b === undefined) {
				var q:QName = a as QName;
				uri = q != null ? q.uri : "";
				localName = q != null ? q.localName : (a == null ? "" : String(a));
			} else {
				uri = a == null ? null : String(a is QName ? QName(a).uri : a);
				localName = b is QName ? QName(b).localName : String(b);
			}
		}

		public function toString():String
		{
			return uri == null ? "*::" + localName : uri == "" ? localName : uri + "::" + localName;
		}

		public function valueOf():QName { return this; }
	}
}
