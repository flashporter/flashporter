package
{
	import flash.display.LoaderInfo;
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
			// 2026-12-19: the SWF's LoaderInfo.applicationDomain is the program's domain (Doodle God's
			// FlashApplication.createInstance: loaderInfo.applicationDomain.getDefinition("IntroClass"))
			var info:LoaderInfo = new LoaderInfo();
			trace(info.applicationDomain == ApplicationDomain.currentDomain,
				info.applicationDomain.hasDefinition("T_ApplicationDomain"),
				info.applicationDomain.getDefinition("T_ApplicationDomain") == T_ApplicationDomain);
		}
	}
}
