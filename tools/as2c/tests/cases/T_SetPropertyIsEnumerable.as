package {
	// Object.prototype.setPropertyIsEnumerable: a dynamic property set not enumerable is left out of for..in,
	// for each, JSON.stringify and propertyIsEnumerable, and still read and written (ECMA-262 3rd ed. DontEnum,
	// avmplus ScriptObject::setAtomPropertyIsEnumerable). It was a no-op
	public class T_SetPropertyIsEnumerable {
		private static function keys(o:*):String {
			var out:Array = [];
			for (var k:String in o) {
				out.push(k);
			}
			out.sort();
			return out.join(",");
		}

		private static function values(o:*):String {
			var out:Array = [];
			for each (var v:* in o) {
				out.push(v);
			}
			out.sort();
			return out.join(",");
		}

		public static function run():void {
			var o:Object = {a: 1, b: 2, c: 3};
			o.setPropertyIsEnumerable("b", false);
			trace(keys(o), values(o), o.propertyIsEnumerable("b"), o.hasOwnProperty("b"), o.b);
			trace(JSON.stringify(o).length, JSON.stringify(o).indexOf('"b"'));
			o.b = 20;
			trace(keys(o), o.b);
			o.setPropertyIsEnumerable("b", true);
			trace(keys(o), o.propertyIsEnumerable("b"));
			o.setPropertyIsEnumerable("c", false);
			delete o.c;
			o.c = 4;
			trace(keys(o), o.propertyIsEnumerable("c"));
			o.setPropertyIsEnumerable("missing", false);
			o.missing = 5;
			trace(keys(o));

			var u:* = {x: 1, y: 2};
			u.setPropertyIsEnumerable("x", false);
			trace(keys(u), u.x);

			var d:SpieDynamic = new SpieDynamic();
			d.extra = 1;
			d.more = 2;
			d.setPropertyIsEnumerable("extra", false);
			trace(keys(d), d.propertyIsEnumerable("extra"), d.extra);

			var a:Array = [1, 2];
			a.tag = "t";
			a.note = "n";
			a.setPropertyIsEnumerable("tag", false);
			trace(a.propertyIsEnumerable("tag"), a.propertyIsEnumerable("note"), a.propertyIsEnumerable(0), a.tag);
		}
	}
}

dynamic class SpieDynamic {
	public var declared:int = 7;
}
