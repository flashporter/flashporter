// flash.system (2026-12-23): the missing members of Capabilities, LoaderContext, Security and System, and System's memory numbers,
// which were all 0.
package {
	import flash.display.Stage;
	import flash.system.ApplicationDomain;
	import flash.system.Capabilities;
	import flash.system.ImageDecodingPolicy;
	import flash.system.JPEGLoaderContext;
	import flash.system.LoaderContext;
	import flash.system.Security;
	import flash.system.SecurityDomain;
	import flash.system.SecurityPanel;
	import flash.system.System;

	public class T_FlashSystem {
		private static var kept:Array = [];

		public static function run():void {
			trace(Capabilities.serverString);
			trace(Capabilities.hasEmbeddedVideo, Capabilities.hasPrinting, Capabilities.hasTLS, Capabilities.hasStreamingVideo,
				Capabilities.hasVideoEncoder, Capabilities.hasAudioEncoder, Capabilities.cpuAddressSize);

			var c:LoaderContext = new LoaderContext(true, ApplicationDomain.currentDomain, SecurityDomain.currentDomain);
			trace(c.checkPolicyFile, c.securityDomain == SecurityDomain.currentDomain, c.imageDecodingPolicy == ImageDecodingPolicy.ON_DEMAND);
			c.allowLoadBytesCodeExecution = false;
			trace(c.allowCodeImport);
			var j:JPEGLoaderContext = new JPEGLoaderContext(0.5);
			trace(j is LoaderContext, j.deblockingFilter, new JPEGLoaderContext().deblockingFilter, j.checkPolicyFile);
			trace(ImageDecodingPolicy.ON_LOAD, SecurityPanel.SETTINGS_MANAGER, Security.disableAVM1Loading);

			var before:Number = System.totalMemoryNumber;
			for (var i:int = 0; i < 2000; i++)
				kept.push(new Array(100));
			trace(before >= 0, System.totalMemoryNumber > 200000, System.totalMemory > 200000, System.privateMemory >= System.totalMemoryNumber,
				System.freeMemory >= 0);
			System.disposeXML(<a><b/></a>);
			System.exit(0);
			trace(System.ime, System.processCPUUsage, System.vmVersion);
			kept = [];
		}
	}
}
