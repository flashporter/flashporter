// flash.system.JPEGLoaderContext: a LoaderContext with the strength of the filter that smooths a JPEG's blocks.
// ADAPTATION: the filter is not there (NativePicture.decodeJpeg): the picture is as with 0, Flash's default.
package flash.system
{
	public class JPEGLoaderContext extends LoaderContext
	{
		public var deblockingFilter:Number;

		public function JPEGLoaderContext(deblockingFilter:Number = 0.0, checkPolicyFile:Boolean = false,
		                                  applicationDomain:ApplicationDomain = null, securityDomain:SecurityDomain = null)
		{
			super(checkPolicyFile, applicationDomain, securityDomain);
			this.deblockingFilter = deblockingFilter;
		}
	}
}
