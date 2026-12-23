// flash.printing.PrintJob: the console has no printer. isSupported is false and start() answers false, as when the user presses
// Cancel in the printer's window; addPage and send without a started job are the errors they are in Flash.
package flash.printing
{
	import flash.display.Sprite;
	import flash.errors.IllegalOperationError;
	import flash.events.EventDispatcher;
	import flash.geom.Rectangle;

	public class PrintJob extends EventDispatcher
	{
		public static function get isSupported():Boolean { return false; }
		public static function get active():Boolean { return false; }

		public function PrintJob()
		{
			super();
		}

		public function get orientation():String { return PrintJobOrientation.PORTRAIT; }
		public function get pageWidth():int { return 0; }
		public function get pageHeight():int { return 0; }
		public function get paperWidth():int { return 0; }
		public function get paperHeight():int { return 0; }

		public function start():Boolean { return false; }

		public function addPage(sprite:Sprite, printArea:Rectangle = null, options:PrintJobOptions = null, frameNum:int = 0):void
		{
			throw new Error("Error #2057: The page could not be added to the print job.", 2057);
		}

		public function send():void {}
	}
}
