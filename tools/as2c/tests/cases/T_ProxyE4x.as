// p.@name, p.@name = value and p..name of a flash.utils.Proxy (2026-12-23): the proxy was taken for XML and nothing of its own
// was asked. By the ActionScript reference (Proxy) they are getProperty and setProperty with the QName of an attribute, which
// isAttribute tells, and getDescendants. isAttribute itself threw #2088 here; it is one of the methods Proxy has a body for.
package {
	import flash.utils.Proxy;
	import flash.utils.flash_proxy;

	public class T_ProxyE4x {
		public static function run():void {
			var p:NodeProxy = new NodeProxy();
			p.@id = 7;
			p.id = "child";
			trace(p.@id, p.id);
			var key:String = "colour";
			p.@[key] = "red";
			trace(p.@colour, p.@[key], p.colour);
			trace(p..leaf);
			trace(p.log.join(" "));
			trace(new Proxy().flash_proxy::isAttribute(new QName("", "x")), new Proxy().flash_proxy::isAttribute("x"));
			try {
				new Proxy().flash_proxy::getDescendants("x");
			} catch (e:Error) {
				trace(e.errorID);
			}
		}
	}
}

import flash.utils.Proxy;
import flash.utils.flash_proxy;

dynamic class NodeProxy extends Proxy {
	public var log:Array = [];
	private var attributes:Object = {};
	private var children:Object = {};

	flash_proxy override function getProperty(name:*):* {
		log.push((flash_proxy::isAttribute(name) ? "get@" : "get ") + QName(name).localName);
		return flash_proxy::isAttribute(name) ? attributes[QName(name).localName] : children[QName(name).localName];
	}

	flash_proxy override function setProperty(name:*, value:*):void {
		if (flash_proxy::isAttribute(name)) {
			attributes[QName(name).localName] = value;
		} else {
			children[QName(name).localName] = value;
		}
	}

	flash_proxy override function getDescendants(name:*):* {
		return ["all", QName(name).localName, name is QName].join(" ");
	}
}
