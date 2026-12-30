#!/usr/bin/bash

# Specific branch, tag, or commit that you want to build
committish=${committish:-"dev"}
# Package release number
pkgrel=${pkgrel:-"1"}
# Install git-archive-all and initialize repository
pip install git-archive-all
git clone https://github.com/qxray/qxray.git
pushd qxray
git checkout ${committish}
# Get git and version specs
TAG=$(git tag -l --points-at HEAD)
COMMIT=$(git rev-parse HEAD)
VERSION=$(cat makespec/VERSION)
VERSIONSUFFIX=$(cat makespec/VERSIONSUFFIX)
# Generate spec variables
rpm_name=qxray
rpm_version=${VERSION}
if [ -n "${TAG}" ]; then
    rpm_name_version=qxray-${TAG##v}
else
    snapinfo=.$(git log -1 --format="%cd" --date=format:"%Y%m%d")git${COMMIT:0:7}
    rpm_name_version=qxray-${COMMIT}
fi
case "${VERSIONSUFFIX}" in
"") ;;
*alpha* | *beta* | *pre* | *rc*)
    extraver=.${VERSIONSUFFIX//"-"/}
    pkgrel=0.${pkgrel}
    ;;
*)
    extraver=.${VERSIONSUFFIX//"-"/}
    pkgrel=1.${pkgrel}
    ;;
esac
rpm_release=${pkgrel}${extraver}${snapinfo}%{?dist}
rpm_source0=${rpm_name_version}.tar.gz
# Generate spec file
# For early commits, the spec file template path is makespec/qxray.spec.in
sed \
    -e "s/@NAME@/${rpm_name}/g" \
    -e "s/@VERSION@/${rpm_version}/g" \
    -e "s/@RELEASE@/${rpm_release}/g" \
    -e "s/@SOURCE0@/${rpm_source0}/g" \
    -e "s/@NAME_VERSION@/${rpm_name_version}/g" \
    packaging/rpm/qxray.spec.in >../qxray.spec
# Generate source tarball
git archive-all --force-submodules ../${rpm_source0}
# Generate source rpm
popd
rpmbuild \
    --define "_sourcedir $(pwd)" \
    --define "_srcrpmdir $(pwd)" \
    -bs qxray.spec
# Clean working directory
rm -rf qxray
