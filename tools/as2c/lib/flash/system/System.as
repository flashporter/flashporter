// flash.system.System: the memory numbers are the collector's (as3/as3gc.c); gc / pause are no-ops (it runs on its own). exit does
// nothing, as in every Flash Player but the stand-alone debugger's.
package flash.system
{
	public final class System
	{
		public static var useCodePage:Boolean = false;

		// what lives as of the last collection and what was made since
		public static function get totalMemory():uint { return uint(NativeGc.memoryUsed()); }
		public static function get totalMemoryNumber():Number { return NativeGc.memoryUsed(); }
		// taken from the machine: all of it, and what of that nothing is in
		public static function get privateMemory():Number { return NativeGc.memoryTaken(); }
		public static function get freeMemory():Number { return Math.max(0, NativeGc.memoryTaken() - NativeGc.memoryUsed()); }
		public static function get processCPUUsage():Number { return 0; }
		public static function get vmVersion():String { return "2.1"; }
		public static function get ime():IME { return null; } // (no input method: Capabilities.hasIME)
		public static function disposeXML(node:XML):void {} // the collector takes it when nothing leads to it
		public static function gc():void {}
		public static function pauseForGCIfCollectionImminent(imminence:Number = 0.75):void {}
		public static function pause():void {}
		public static function resume():void {}
		public static function exit(code:uint):void {}
		public static function setClipboard(string:String):void {}
	}
}
