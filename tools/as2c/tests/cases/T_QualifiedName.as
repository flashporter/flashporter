package
{
	import casepkg2.CaseBase;
	import casepkg3.OnlyHere;
	import flash.display.BitmapData;
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.events.Event;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;
	import flash.utils.Dictionary;
	import flash.utils.describeType;
	import flash.utils.getDefinitionByName;
	import flash.utils.getQualifiedClassName;
	import flash.utils.getQualifiedSuperclassName;

	// 2026-12-23, Demons vs Fairyland: a spell finds its numbers by its class's name,
	// `name = getQualifiedClassName(this); name.slice(name.lastIndexOf("::") + 2)`. The name came without its package
	// ("SortZone", not "_8C::SortZone"), so the slice took the first letter off and the level never opened.
	// Flash's name is "package::Class", and the class alone in the empty package (the documentation of flash.utils).
	public class T_QualifiedName
	{
		public static function run():void
		{
			var here:OnlyHere = new OnlyHere();
			var name:String = getQualifiedClassName(here);
			trace(name, name.slice(name.lastIndexOf("::") + 2), getQualifiedClassName(OnlyHere));
			trace(getQualifiedClassName(new T_QualifiedName()), getQualifiedClassName(T_QualifiedName));
			trace(getQualifiedClassName(new Sprite()), getQualifiedClassName(new MovieClip()), getQualifiedClassName(new Event("a")));
			trace(getQualifiedClassName(new Point()), getQualifiedClassName(new Rectangle()));
			trace(getQualifiedClassName(Point), getQualifiedClassName(new BitmapData(1, 1)), getQualifiedClassName(new ByteArray()));
			trace(getQualifiedClassName([]), getQualifiedClassName({}), getQualifiedClassName(""), getQualifiedClassName(true));
			trace(getQualifiedSuperclassName(here), getQualifiedSuperclassName(MovieClip), getQualifiedSuperclassName(new Object()));
			// the words an object and a class print have no package
			trace(here, OnlyHere, new Sprite());
			// the name finds the class again, with both ways of writing it
			trace(getDefinitionByName(name) == OnlyHere, getDefinitionByName("casepkg3.OnlyHere") == OnlyHere,
				getDefinitionByName(getQualifiedClassName(new Sprite())) == Sprite);
			trace(describeType(here).@name, describeType(here).@base, describeType(OnlyHere).@name);
		}
	}
}
