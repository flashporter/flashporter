package
{
	import flash.system.ApplicationDomain;

	public class T_ApplicationDomain
	{
		public static function run():void
		{
			// one domain: the program's definitions. What is in it beyond the SWF's own classes is the
			// player's (not asked here: Flash keeps the built-ins in another domain).
			var names:Vector.<String> = ApplicationDomain.currentDomain.getQualifiedDefinitionNames();
			trace(names.length > 0);
			trace(names.indexOf("T_ApplicationDomain") >= 0);
		}
	}
}
