package {
	import flash.utils.Proxy;
	import flash.utils.flash_proxy;

	// flash.utils.Proxy: names the subclass does not declare go to its flash_proxy methods (getProperty,
	// setProperty, callProperty, hasProperty, deleteProperty, nextNameIndex / nextName / nextValue). Before, a
	// class extending Proxy did not translate
	public class T_ProxyClass {
		public static function run():void {
			var p:* = new MapProxy();
			p.alpha = 1;
			p["beta"] = 2;
			trace(p.alpha, p.beta, p.gamma, p.declared);
			trace("alpha" in p, "gamma" in p, "declared" in p);
			trace(p.sum(10, 20), p.size());
			trace(delete p.alpha, "alpha" in p, delete p.declared, p.declared);
			var names:Array = [];
			for (var k:String in p) {
				names.push(k);
			}
			var values:Array = [];
			for each (var v:* in p) {
				values.push(v);
			}
			trace(names.join(","), values.join(","));
			var nameType:MapProxy = p;
			trace(nameType.lastNameWasQName);
			try {
				new Proxy().flash_proxy::getProperty("x");
			} catch (e:Error) {
				trace(e.errorID);
			}
		}
	}
}

import flash.utils.Proxy;
import flash.utils.flash_proxy;

dynamic class MapProxy extends Proxy {
	public var declared:String = "field";
	public var lastNameWasQName:Boolean;
	private var keys:Array = [];
	private var values:Object = {};

	public function size():int {
		return keys.length;
	}

	flash_proxy override function getProperty(name:*):* {
		lastNameWasQName = name is QName;
		return values[String(name)];
	}

	flash_proxy override function setProperty(name:*, value:*):void {
		var key:String = String(name);
		if (keys.indexOf(key) < 0) {
			keys.push(key);
		}
		values[key] = value;
	}

	flash_proxy override function hasProperty(name:*):Boolean {
		return keys.indexOf(String(name)) >= 0;
	}

	flash_proxy override function deleteProperty(name:*):Boolean {
		var at:int = keys.indexOf(String(name));
		if (at < 0) {
			return false;
		}
		keys.splice(at, 1);
		delete values[String(name)];
		return true;
	}

	flash_proxy override function callProperty(name:*, ...rest):* {
		var total:Number = 0;
		for each (var n:Number in rest) {
			total += n;
		}
		return String(name) + "=" + total;
	}

	flash_proxy override function nextNameIndex(index:int):int {
		return index < keys.length ? index + 1 : 0;
	}

	flash_proxy override function nextName(index:int):String {
		return keys[index - 1];
	}

	flash_proxy override function nextValue(index:int):* {
		return values[keys[index - 1]];
	}
}
