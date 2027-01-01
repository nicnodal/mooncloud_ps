// PiPL (how Photoshop finds the filter) and aete (names of its settings).
#include "PIDefines.h"
#ifdef __PIMac__
	#include "PIGeneral.r"
	#include "PIUtilities.r"
#elif defined(__PIWin__)
	#define Rez
	#include "PIGeneral.h"
	#include "PIUtilities.r"
#endif
#include "PITerminology.h"
#include "PIActions.h"
#include "terminology.h"

resource 'PiPL' ( mcResourceID, mcPluginName, purgeable )
{
	{
		Kind { Filter },
		Name { mcPluginName "..." },
		Category { mcVendorName },
		Version { (latestFilterVersion << 16 ) | latestFilterSubVersion },
		#ifdef __PIMac__
			CodeMacARM64 { "PluginMain" },
			CodeMacIntel64 { "PluginMain" },
		#else
			CodeWin64X86 { "PluginMain" },
		#endif
		SupportedModes
		{
			noBitmap, doesSupportGrayScale,
			noIndexedColor, doesSupportRGBColor,
			noCMYKColor, noHSLColor,
			noHSBColor, noMultichannel,
			noDuotone, noLABColor
		},
		HasTerminology { mcSuiteID, mcEventID, mcResourceID, mcScope },
		EnableInfo
		{
			"in (PSHOP_ImageMode, GrayScaleMode, RGBMode,"
			"Gray16Mode, RGB48Mode, Gray32Mode, RGB96Mode)"
		},
		PlugInMaxSize { 2000000, 2000000 },
		FilterLayerSupport { doesSupportFilterLayers },
		FilterCaseInfo
		{
			{
				/* Flat data, no selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Flat data with selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Floating selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Editable transparency, no selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Editable transparency, with selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Preserved transparency, no selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination,
				/* Preserved transparency, with selection */
				inStraightData, outStraightData,
				doNotWriteOutsideSelection,
				doesNotFilterLayerMasks,
				doesNotWorkWithBlankData,
				copySourceToDestination
			}
		}
	}
};

resource 'aete' ( mcResourceID, mcPluginName " dictionary", purgeable )
{
	1, 0, english, roman,
	{
		mcVendorName,
		"Mooncloud Photoshop filters",
		mcSuiteID,
		1,
		1,
		{
			mcPluginName,
			"rotate an equirectangular panorama",
			mcSuiteID,
			mcEventID,
			NO_REPLY,
			IMAGE_DIRECT_PARAMETER,
			{
				"yaw", mcKeyYaw, typeFloat, "degrees, positive moves right", flagsSingleParameter,
				"pitch", mcKeyPitch, typeFloat, "degrees, positive moves up", flagsSingleParameter,
				"roll", mcKeyRoll, typeFloat, "degrees, positive is counter-clockwise", flagsSingleParameter,
				"sampling", mcKeySampling, typeInteger, "0 smooth, 1 sharp", flagsSingleParameter,
				"layout", mcKeyLayout, typeInteger, "0 full sphere, 1 sky only", flagsSingleParameter
			}
		},
		{},
		{},
		{}
	}
};
