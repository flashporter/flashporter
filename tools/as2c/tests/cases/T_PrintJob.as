// flash.printing (2026-12-23): the classes were missing, and a program with a "print" button did not translate.
package {
	import flash.display.Sprite;
	import flash.printing.PrintJob;
	import flash.printing.PrintJobOptions;
	import flash.printing.PrintJobOrientation;

	public class T_PrintJob {
		public static function run():void {
			var job:PrintJob = new PrintJob();
			trace(PrintJob.isSupported, job.start(), job.pageWidth, job.orientation == PrintJobOrientation.PORTRAIT, new PrintJobOptions(true).printAsBitmap);
			try {
				job.addPage(new Sprite());
			} catch (e:Error) {
				trace(e.errorID);
			}
		}
	}
}
