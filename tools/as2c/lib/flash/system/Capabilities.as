// flash.system.Capabilities on the 3DS: a stand-alone player (playerType "StandAlone"), no debugger;
// version in the Flash form "<platform> <major>,<minor>,<build>,<internal>" so code that splits it
// keeps working; the screen is the 3DS top screen.
// ADAPTATION: the values are fixed to the 3DS (os "3DS", ARM, 400x240); the PC build reports them too.
package flash.system
{
	public final class Capabilities
	{
		public static const avHardwareDisable:Boolean = true;
		public static const cpuAddressSize:Number = 32;
		public static const cpuArchitecture:String = "ARM";
		public static const hasAccessibility:Boolean = false;
		public static const hasAudio:Boolean = true;
		public static const hasAudioEncoder:Boolean = false;
		public static const hasEmbeddedVideo:Boolean = true; // a SWF's own video (flash/video_decode.c)
		public static const hasMP3:Boolean = false;
		public static const hasPrinting:Boolean = false;
		public static const hasScreenBroadcast:Boolean = false;
		public static const hasScreenPlayback:Boolean = false;
		public static const hasStreamingAudio:Boolean = false;
		public static const hasStreamingVideo:Boolean = false;
		public static const hasTLS:Boolean = false;
		public static const hasVideoEncoder:Boolean = false;
		public static const hasIME:Boolean = false;
		public static const isDebugger:Boolean = false;
		public static const isEmbeddedInAcrobat:Boolean = false;
		public static const language:String = "en";
		public static const localFileReadDisable:Boolean = false;
		public static const languages:Array = ["en"];
		public static const maxLevelIDC:String = "";
		public static const manufacturer:String = "as2c 3DS";
		public static const os:String = "3DS";
		public static const pixelAspectRatio:Number = 1;
		public static const playerType:String = "StandAlone";
		public static const screenColor:String = "color";
		public static const screenDPI:Number = 132;
		public static const screenResolutionX:Number = 400;
		public static const screenResolutionY:Number = 240;
		public static const supports32BitProcesses:Boolean = false;
		public static const supports64BitProcesses:Boolean = false;
		public static const touchscreenType:String = "stylus";
		public static const version:String = "3DS 11,0,0,0";

		private static function pair(name:String, value:*):String
		{
			return name + "=" + (value is Boolean ? (value ? "t" : "f") : encodeURIComponent(String(value)));
		}

		// the values above as Flash Player sends them to a server (Adobe's reference names the letters)
		public static function get serverString():String
		{
			return [pair("A", hasAudio), pair("SA", hasStreamingAudio), pair("SV", hasStreamingVideo), pair("EV", hasEmbeddedVideo),
				pair("MP3", hasMP3), pair("AE", hasAudioEncoder), pair("VE", hasVideoEncoder), pair("ACC", hasAccessibility),
				pair("PR", hasPrinting), pair("SP", hasScreenPlayback), pair("SB", hasScreenBroadcast), pair("DEB", isDebugger),
				pair("V", version), pair("M", manufacturer), pair("R", screenResolutionX + "x" + screenResolutionY),
				pair("DP", screenDPI), pair("COL", screenColor), pair("AR", pixelAspectRatio.toFixed(1)), pair("OS", os),
				pair("L", language), pair("IME", hasIME), pair("PT", playerType), pair("AVD", avHardwareDisable),
				pair("LFD", localFileReadDisable), pair("TLS", hasTLS), pair("ML", maxLevelIDC)].join("&");
		}

		public static function hasMultiChannelAudio(type:String):Boolean
		{
			return false;
		}
	}
}
