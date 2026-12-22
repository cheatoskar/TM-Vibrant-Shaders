# Writes SHA256SUMS.txt for the release files in DIR (sha256sum format).
get_filename_component(DIR "${DIR}" ABSOLUTE)
set(files TM-Vibrant-Shaders.zip TMVibrantShaders.dll)
# The Horizon modules' zip (release_zip makes it: TMVS-<modules version>-horizon.zip).
file(GLOB horizon_zips RELATIVE "${DIR}" "${DIR}/TMVS-*-horizon.zip")
list(SORT horizon_zips)
list(APPEND files ${horizon_zips})
# The standalone clips mod, once clips_zip made it.
if(EXISTS "${DIR}/TM-Clips.zip")
  list(APPEND files TM-Clips.zip)
endif()
# OpenAL Soft's source archive (beside the soft_oal.dll the zips carry).
file(GLOB openal_sources RELATIVE "${DIR}" "${DIR}/openal-soft-*.tar.bz2")
list(APPEND files ${openal_sources})
# The packages for OpenTMF (tools/opentmf/package.py), once the CI has put them there. TM Horizon's hub takes only a ZIP
# this list names.
file(GLOB opentmf_zips RELATIVE "${DIR}" "${DIR}/tmvs-look-*-windows-x64.zip" "${DIR}/tmvs-look-*-linux-x64.zip" "${DIR}/tmvs-look-*-android-arm64.zip")
list(SORT opentmf_zips)
list(APPEND files ${opentmf_zips})
set(out "")
foreach(file ${files})
  file(SHA256 "${DIR}/${file}" hash)
  string(APPEND out "${hash}  ${file}\n")
endforeach()
# LF line endings, so `sha256sum -c SHA256SUMS.txt` works too.
file(CONFIGURE OUTPUT "${DIR}/SHA256SUMS.txt" CONTENT "${out}" NEWLINE_STYLE UNIX)
message(STATUS "SHA256SUMS.txt:\n${out}")
