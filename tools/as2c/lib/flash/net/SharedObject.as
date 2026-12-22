// flash.net.SharedObject (local only): `data` kept in a file of the console's data folder
// (NativeFile.writeData, one file per name), written by flush() and by the program's end in Flash
// (here: flush(), close() and clear(); not at the end: a console program is switched off, it does not
// end; keep() instead, now and then). The values: null, undefined, Boolean, Number, String, Array, Object, Date, XML (Anodyne keeps its
// world state in XML), ByteArray (Snailiad keeps its whole save in one: it was written as an empty Object,
// so no game was ever continued, 2026-11-23, T_SharedObjectBytes), objects (their dynamic and public
// fields): one of a class with an alias (registerClassAlias) comes back as that class (T_SaveAlias),
// any other as a plain Object, as in Flash.
package flash.net
{
	import flash.events.EventDispatcher;
	import flash.utils.ByteArray;
	import flash.utils.getQualifiedClassName;

	public class SharedObject extends EventDispatcher
	{
		public static var aliases:Object = {};
		public static var defaultObjectEncoding:uint = 3;
		private static var _open:Object = {};
		private static const HEX:String = "0123456789abcdef";

		public var data:Object = {};
		public var objectEncoding:uint = 3;
		public var client:Object;
		public var fps:Number = 0;
		private var _name:String;
		private var _own:Boolean = false; // the game writes it itself (flush, close)
		private var _written:uint = 0;    // NativeFile.dataHash of what is in the file

		public function SharedObject()
		{
			super();
		}

		// the file of a (name, localPath) pair, different for every pair (audit F3DS-01, 2026-11-25): the
		// old `localPath + "_" + name` gave ("c", "/a_b") and ("b_c", "/a") one save, and the data folder's
		// file names (letters, digits - _ . only) joined more. Here every other character, "_" too, is
		// "_" and four hex digits, and "__" (which no escape makes) parts the path from the name. A plain
		// name without a path keeps its old file name. Very long names end in a hash (file name length).
		// Capital letters are escaped too: the SD card (FAT) and Windows see "Slot" and "slot" as one
		// file, so two saves told apart only by case were one (audit DS-02, 2026-11-26). The names of
		// the naming before (capitals kept) are still read: fileNameCased.
		public static function fileName(name:String, localPath:String = null):String
		{
			return named(name, localPath, true);
		}

		private static function fileNameCased(name:String, localPath:String = null):String
		{
			return named(name, localPath, false);
		}

		private static function named(name:String, localPath:String, capitals:Boolean):String
		{
			var file:String = (localPath == null ? "" : escape(localPath, capitals) + "__") + escape(name == null ? "null" : name, capitals);
			if (file.length > 150)
				file = file.substr(0, 120) + "_h" + hash(file, 5381) + hash(file, 2166136261);
			return file;
		}

		private static function escape(s:String, capitals:Boolean):String
		{
			var out:String = "";
			for (var i:int = 0; i < s.length; i++) {
				var c:int = s.charCodeAt(i);
				if ((c >= 48 && c <= 57) || (!capitals && c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c == 45 || c == 46)
					out += s.charAt(i);
				else
					out += "_" + HEX.charAt((c >> 12) & 15) + HEX.charAt((c >> 8) & 15) + HEX.charAt((c >> 4) & 15) + HEX.charAt(c & 15);
			}
			return out;
		}

		private static function hash(s:String, h:uint):String
		{
			for (var i:int = 0; i < s.length; i++)
				h = uint((h ^ s.charCodeAt(i)) * 16777619);
			var out:String = "";
			for (var k:int = 28; k >= 0; k -= 4)
				out += HEX.charAt((h >> k) & 15);
			return out;
		}

		public static function getLocal(name:String, localPath:String = null, secure:Boolean = false):SharedObject
		{
			var key:String = fileName(name, localPath);
			if (_open[key] != null)
				return _open[key];
			var so:SharedObject = new SharedObject();
			so._name = key;
			var text:String = NativeFile.readData(key);
			if (text == null) {
				// a save written under an older file name is read once; the next flush writes the new one:
				// capitals kept (before DS-02), then `localPath + "_" + name` (before F3DS-01)
				var cased:String = fileNameCased(name, localPath);
				if (cased != key)
					text = NativeFile.readData(cased);
			}
			if (text == null) {
				var old:String = (localPath == null ? "" : localPath + "_") + name;
				if (old != key)
					text = NativeFile.readDataLegacy(old); // ("/" in it: the old file name had '_')
			}
			if (text != null) {
				var parsed:* = decode(text, [0]);
				if (parsed != null && typeof parsed == "object")
					so.data = parsed;
			}
			so._written = NativeFile.dataHash(so.data);
			_open[key] = so;
			return so;
		}

		public static function getRemote(name:String, remotePath:String = null, persistence:Object = false, secure:Boolean = false):SharedObject
		{
			return getLocal(name);
		}

		// The player calls this every few seconds (platform/flash/flash_port.c). ADAPTATION: Flash writes the saves that
		// changed when the program ends; a console program is switched off. Only those the game never writes
		// itself: Lume's "Save" sets data and leaves the rest to Flash (2026-12-22, T_SaveKept)
		public static function keep():void
		{
			for each (var so:SharedObject in _open) {
				if (so._own)
					continue;
				var now:uint = NativeFile.dataHash(so.data);
				if (now != so._written && NativeFile.writeData(so._name, encode(so.data)))
					so._written = now;
			}
		}

		public function flush(minDiskSpace:int = 0):String
		{
			// a write that failed (SD card full or read-only, no data folder) is Flash's Error #2130,
			// not "flushed" (2026-11-22: the result of the write was not looked at)
			_own = true;
			if (_name == null) // `new SharedObject()`, not getLocal: it has no file (audit NK8)
				return SharedObjectFlushStatus.FLUSHED;
			if (!NativeFile.writeData(_name, encode(data)))
				throw new Error("Error #2130: Unable to flush SharedObject.", 2130);
			return SharedObjectFlushStatus.FLUSHED;
		}

		public function clear():void
		{
			data = {};
			if (_name != null)
				NativeFile.writeData(_name, encode(data));
		}

		// a local save is written when it is closed, as in Flash (flush's documentation: "when you call
		// SharedObject.clear() or SharedObject.close()"); Level Up! saves its progress with close() alone
		// (T_SaveClose, 2026-12-11). A failed write throws nothing here: Flash's close() reports nothing.
		public function close():void
		{
			_own = true;
			if (_name != null)
				NativeFile.writeData(_name, encode(data));
		}
		public function connect(myConnection:Object, params:String = null):void {}
		public function send(...args):void {}

		public function setProperty(propertyName:String, value:Object = null):void
		{
			data[propertyName] = value;
		}

		public function setDirty(propertyName:String):void {}

		public function get size():uint
		{
			return encode(data).length;
		}

		// ---- a text form of the values -----------------------------------------------------------
		public static function encode(v:*):String
		{
			return encodeValue(NativeFile.savedForm(v), []);
		}

		private static function encodeValue(v:*, stack:Array):String
		{
			if (v === undefined) return "u";
			if (v === null) return "n";
			if (v is Boolean) return v ? "t" : "f";
			if (v is Number) return "d" + String(v) + ";";
			if (v is String) return "s" + String(v).length + ":" + v;
			if (v is Date) return "D" + (v as Date).getTime() + ";";
			if (v is XML) {
				var x:String = (v as XML).toXMLString();
				return "x" + x.length + ":" + x;
			}
			var out:String;
			if (v is ByteArray) {
				// its bytes as hex digits (any byte value; the file stays text)
				// (at once in C: a string per byte and an Array of them were 40 % of Snailiad's save frame's
				// allocations; audit, 2026-11-26)
				var ba:ByteArray = v as ByteArray;
				return "b" + ba.length + ":" + NativeFile.hexOf(ba);
			}
			if ((v is Array || typeof v == "object") && stack.indexOf(v) >= 0)
				throw new Error("Error #2130: SharedObject cannot encode a cyclic structure.", 2130);
			stack.push(v);
			try {
				if (v is Array) {
					var a:Array = v as Array;
					out = "a" + a.length + ":";
					for (var i:int = 0; i < a.length; i++) {
						// a hole stays one (AMF writes only the indices that exist): "h"; written as undefined it came back
						// as an item that `for each` visits
						out += a.hasOwnProperty(i) ? encodeValue(a[i], stack) : "h";
					}
					return out;
				}
				// the public variables of the object's class first (AMF writes them; for...in does not list
				// them: audit AUD-041), then its dynamic properties. They come back as an Object's properties.
				var keys:Array = NativeReflect.publicVars(v) as Array;
				for (var k:String in v)
					if (keys.indexOf(k) < 0)
						keys.push(k);
				// an object of a class with an alias (registerClassAlias): "c", the alias, then the object, so it
				// comes back as that class (AMF writes the alias too; T_SaveAlias)
				out = "";
				var own:String = null;
				for (var alias:String in aliases) {
					if (own == null)
						own = getQualifiedClassName(v);
					if (getQualifiedClassName(aliases[alias]) == own) {
						out = "c" + encodeValue(alias, stack);
						break;
					}
				}
				out += "o" + keys.length + ":";
				for (i = 0; i < keys.length; i++)
					out += encodeValue(keys[i], stack) + encodeValue(v[keys[i]], stack);
				return out;
			} finally {
				stack.pop();
			}
		}

		// at[0]: the read position
		public static function decode(s:String, at:Array):*
		{
			if (s == null || at[0] < 0 || at[0] >= s.length)
				return undefined;
			var c:String = s.charAt(at[0]++);
			if (c == "c") {
				// an object of a class with an alias: a new object of the class the program gave that alias,
				// its values set by name (as Flash: the constructor without arguments, then the fields). An
				// alias the program did not register gives the plain Object.
				var aliasName:String = decode(s, at);
				var values:* = decode(s, at);
				var cls:Class = aliases[aliasName] as Class;
				if (cls == null || values == null)
					return values;
				var made:* = new cls();
				for (var field:String in values)
					made[field] = values[field];
				return made;
			}
			if (c == "u") return undefined;
			if (c == "n") return null;
			if (c == "t") return true;
			if (c == "f") return false;
			var end:int;
			if (c == "d" || c == "D") {
				end = s.indexOf(";", at[0]);
				if (end < 0)
					return undefined;
				var num:Number = Number(s.substring(at[0], end));
				at[0] = end + 1;
				return c == "d" ? num : new Date(num);
			}
			end = s.indexOf(":", at[0]);
			if (end < 0)
				return undefined;
			var n:int = int(s.substring(at[0], end));
			at[0] = end + 1;
			if (n < 0 || n > s.length - at[0])
				return undefined;
			if (c == "b") {
				if (n * 2 > s.length - at[0])
					return undefined;
				var whole:* = NativeFile.bytesOfHex(s, at[0], n); // all hex digits: at once in C
				if (whole != null) {
					at[0] += n * 2;
					return whole;
				}
				var bytes:ByteArray = new ByteArray();
				for (var k2:int = 0; k2 < n; k2++)
					bytes.writeByte(parseInt(s.substr(at[0] + k2 * 2, 2), 16));
				at[0] += n * 2;
				bytes.position = 0;
				return bytes;
			}
			if (c == "s" || c == "x") {
				var str:String = s.substr(at[0], n);
				at[0] += n;
				return c == "s" ? str : new XML(str);
			}
			if (c == "a") {
				var a:Array = [];
				for (var i:int = 0; i < n; i++) {
					if (at[0] < s.length && s.charAt(at[0]) == "h") {
						at[0]++; // a hole: no item
						continue;
					}
					a[i] = decode(s, at);
				}
				a.length = n;
				return a;
			}
			var o:Object = {};
			for (i = 0; i < n; i++) {
				var key:String = decode(s, at);
				o[key] = decode(s, at);
			}
			return o;
		}
	}
}
