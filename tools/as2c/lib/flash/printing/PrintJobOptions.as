package flash.printing
{
	public class PrintJobOptions
	{
		public var printAsBitmap:Boolean;
		public var pixelsPerInch:Number = NaN;

		public function PrintJobOptions(printAsBitmap:Boolean = false)
		{
			this.printAsBitmap = printAsBitmap;
		}
	}
}
