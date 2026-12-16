#ifndef VERSION_H
#define VERSION_H

const char *get_version_string(void);
int get_version_major(void);
int get_version_minor(void);
int get_version_patch(void);
char *get_version_label(void);

/**
 * @brief Name of this HD remaster build ("dev" unless the build sets OMF_HD_EDITION), e.g. "hd.1".
 * @details Separate from the version string, which the netplay lobby compares with upstream OpenOMF.
 */
const char *get_hd_edition_string(void);

#endif // VERSION_H
