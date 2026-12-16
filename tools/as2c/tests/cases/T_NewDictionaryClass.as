package
{
	import flash.utils.Dictionary;
	import flash.utils.getDefinitionByName;

	// `new c()` where c is the class Dictionary, found by its name: null came back ("not supported")
	public class T_NewDictionaryClass
	{
		public static function run():void
		{
			var c:Class = getDefinitionByName("flash.utils.Dictionary") as Class;
			var d:* = new c();
			d["a"] = 5;
			var key:Object = {};
			d[key] = "by object";
			trace(d["a"], d[key], d is Dictionary);
			var weak:* = new c(true);
			weak["k"] = 1;
			trace(weak["k"]);
			var s:Class = String;
			trace(new s(null), new s(undefined));
		}
	}
}
