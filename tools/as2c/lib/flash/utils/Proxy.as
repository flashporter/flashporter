// flash.utils.Proxy: a class whose subclass decides what reading, writing, calling, deleting, `in` and for..in
// do on the names it does not declare; also p.@name and p..name when p's type is such a class. The runtime calls these methods
// for such names (as3rt.c proxy_*); each
// throws IllegalOperationError #2088 unless the subclass overrides it, as Flash's own Proxy does. The methods are
// in the flash_proxy namespace in Flash; as2c drops namespaces, so they are public here
package flash.utils
{
	import flash.errors.IllegalOperationError;

	public class Proxy
	{
		private static function notImplemented(method:String):* {
			throw new IllegalOperationError("Error #2088: The Proxy class does not implement " + method +
				". It must be overridden by a subclass.", 2088);
		}

		public function getProperty(name:*):* { return notImplemented("getProperty"); }
		public function setProperty(name:*, value:*):void { notImplemented("setProperty"); }
		public function callProperty(name:*, ...rest):* { return notImplemented("callProperty"); }
		public function hasProperty(name:*):Boolean { return notImplemented("hasProperty"); }
		public function deleteProperty(name:*):Boolean { return notImplemented("deleteProperty"); }
		public function getDescendants(name:*):* { return notImplemented("getDescendants"); }
		// (Flash's own: true for the QName that p.@name gives to getProperty)
		public function isAttribute(name:*):Boolean { return name is QName && (name as QName).attributeName; }
		public function nextNameIndex(index:int):int { return notImplemented("nextNameIndex"); }
		public function nextName(index:int):String { return notImplemented("nextName"); }
		public function nextValue(index:int):* { return notImplemented("nextValue"); }
	}
}
