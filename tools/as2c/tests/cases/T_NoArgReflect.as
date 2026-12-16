package
{
	import flash.utils.describeType;
	import flash.utils.getQualifiedClassName;
	import flash.utils.getQualifiedSuperclassName;

	// XML(), describeType(), getQualifiedClassName() and getQualifiedSuperclassName() called with no argument
	// (code built without strict mode): the translator read args[0] and crashed (review note on #81). XML() is an
	// empty text node; the others take undefined, whose type Flash names "void".
	public class T_NoArgReflect
	{
		public static function run():void
		{
			var x:XML = XML();
			trace(x.toXMLString() == "", x.length());
			var d:XML = describeType();
			trace(d != null);
			trace(getQualifiedClassName(), getQualifiedClassName(undefined), getQualifiedClassName(null));
			trace(getQualifiedSuperclassName());
		}
	}
}
