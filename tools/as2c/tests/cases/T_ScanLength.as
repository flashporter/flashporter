package
{
	// Code scan 2026-11-27 KS-04: a.length = a.length - 1 on an empty Array is uint 4294967295. The list
	// doubled its capacity until the uint wrapped to 0: an endless loop. It was then RangeError #1005; since an
	// Array keeps a length past its items (as3rt.h As3List.farLength, 2026-12-16), it is that length, as in Flash.
	public class T_ScanLength
	{
		public static function run():void
		{
			var a:Array = [];
			try {
				a.length = a.length - 1;
				trace("length " + a.length);
			} catch (e:RangeError) {
				trace("caught " + e.errorID);
			}
			trace(a.length);
			a.length = 3;
			trace(a.length, a[2]);
		}
	}
}
