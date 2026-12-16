#pragma once

// RF 0x00512A69 / 0x00512CA9 compare Face+0x04, the raw RF plane
// normal Y, against binary64 0.100000001490116119384765625 (promoted
// 0.1f). The field is tested before any solid-to-world vertex transform.
// `test ah,5; jp` admits >= and unordered; preserve that branch here.
// Topology admission separately rejects nonfinite source normals.
// Do not normalize or substitute polygon area: version-167+ RFL loading
// copies the authored plane verbatim through 0x00530903.
inline constexpr bool RfOriginalProjectedShadowNormalAdmitted(const float RfPlaneNormalY)
{
    return !(RfPlaneNormalY < 0.1f);
}
