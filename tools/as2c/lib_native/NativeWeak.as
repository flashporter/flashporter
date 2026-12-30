// Declarations only (tools/as2c/lib_native): a listener whose object is held weakly (as3/as3rt.c
// NativeWeak_*): hold() gives null for anything but a method closure (obj.method).
package
{
	public class NativeWeak
	{
		public static function hold(listener:*):* { return null; }
		public static function get(holder:*):* { return null; }
		public static function same(holder:*, listener:*):Boolean { return false; }
		// an object held weakly: a cell for it; the object of a cell, null once it is dead. Read into a local variable only:
		// to store it keeps it alive. reached(): it is known to live (as3/as3.h as3_gc_reached)
		public static function cell(o:Object):* { return null; }
		public static function peek(cell:*):Object { return null; }
		// after a look through many cells, by the caller of the function that looked: nothing on the C stack still points to them
		public static function lookedAt():void {}
		public static function reached(o:Object):Boolean { return true; }
		// the collections so far, and how many there must have been for what is let go now to be known dead
		public static function collections():int { return 0; }
		public static function surelyAt():int { return 0; }
		// a collection is wanted at the next safe point (as3/as3.h as3_gc_asked)
		public static function ask():void {}
		// the object that holds what a program writes to names it never declared, null: none was written; one of them does not count
		// as a reference in a collection at the next safe point, and has its value again if something else held it
		public static function globals(make:Boolean = false):Object { return null; }
		public static function globalAside(name:String):void {}
	}
}
