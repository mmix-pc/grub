#!/usr/bin/bash
#
# Regenerate the GNU GRUB manuals for a release and publish them to the GRUB
# web site CVS repository on Savannah.
#
# Usage: SAVANNAH_CVS_USER=<user> gnu-grub-update-doc.sh <version>
#   e.g. SAVANNAH_CVS_USER=jdoe gnu-grub-update-doc.sh 2.16

set -xeu -o pipefail
export PS4='# ${BASH_SOURCE}:${LINENO}: ${FUNCNAME:+${FUNCNAME[0]}() }- [${SHLVL},${BASH_SUBSHELL},$?]'

usage ()
{
    echo "Usage: SAVANNAH_CVS_USER=<user> $0 <version>" >&2
    exit 1
}

[ $# -eq 1 ] || usage
[ -n "${SAVANNAH_CVS_USER:-}" ] || usage

# globals
version=$1
release=grub-$version
manuals="grub grub-dev"
wd=$(mktemp -d "$PWD/web_update_$(date +%Y%m%d).XXXXXX")
cvs_wc=$wd/web_grub_working

{
    # Generate a default build from the release tag (also makes sure nothing
    # is broken) and prepare the environment for docs generation
    git clone https://gitlab.freedesktop.org/gnu-grub/grub.git -b "$release" --depth 1 "$wd/$release"
    cd "$wd/$release"
    ./bootstrap && ./configure && make --quiet
}

{
    # Docs generation, done before touching the web repository so a failure
    # here leaves the published documentation untouched
    cd "$wd/$release/docs"

    GENDOCS_TEMPLATE_DIR=../gnulib/doc \
	../gnulib/build-aux/gendocs.sh --email bug-grub@gnu.org \
	-o "$wd/manual/grub"      grub      "GNU GRUB Manual"

    GENDOCS_TEMPLATE_DIR=../gnulib/doc \
	../gnulib/build-aux/gendocs.sh --email bug-grub@gnu.org \
	-o "$wd/manual/grub-dev"  grub-dev  "GNU GRUB Developer Manual"
}

{
    # Check out the GRUB web site, used as the working dir
    cd "$wd"
    cvs -z 9 -d ":ext:${SAVANNAH_CVS_USER}@cvs.savannah.gnu.org:/web/grub" co -P -d web_grub_working grub
}

ci_paths=()

for m in $manuals; do
    cd "$cvs_wc"
    mkdir -p "manual/$m"
    ci_paths+=("manual/$m")

    # Files of the published manual (excluding the legacy one) and of the new one
    find "manual/$m" \( -name CVS -o -name legacy \) -prune -o -type f -print | sort > "$wd/$m.old"
    (cd "$wd" && find "manual/$m" -type f) | sort > "$wd/$m.new"

    # Remove files no longer generated. Files present in both lists are just
    # overwritten below and committed as modifications. The emptiness checks
    # matter: cvs without file arguments acts on the whole tree.
    mapfile -t stale < <(comm -23 "$wd/$m.old" "$wd/$m.new")
    if [ ${#stale[@]} -gt 0 ]; then
	cvs remove -f "${stale[@]}"
    fi

    # Not cp -a: copied files need fresh mtimes, otherwise cvs may consider
    # them unmodified and skip them on commit
    cp -R "$wd/manual/$m/." "manual/$m/"

    # Fix dir/file permissions
    find "manual/$m" -name CVS -prune -o -type f -exec chmod 644 {} +
    find "manual/$m" -name CVS -prune -o -type d -exec chmod 755 {} +

    # Add new directories (find lists parents before children)
    while IFS= read -r d; do
	[ -d "$d/CVS" ] || cvs add "$d"
    done < <(find "manual/$m" \( -name CVS -o -name legacy \) -prune -o -type d -print)

    # Make sure already tracked binary files are in binary mode
    mapfile -t kept_bin < <(comm -12 "$wd/$m.old" "$wd/$m.new" | grep -E '\.(gz|pdf)$')
    if [ ${#kept_bin[@]} -gt 0 ]; then
	cvs admin -kb "${kept_bin[@]}"
    fi

    # Add new files, binary ones with -kb
    mapfile -t added_bin < <(comm -13 "$wd/$m.old" "$wd/$m.new" | grep -E '\.(gz|pdf)$')
    mapfile -t added_txt < <(comm -13 "$wd/$m.old" "$wd/$m.new" | grep -v -E '\.(gz|pdf)$')
    if [ ${#added_bin[@]} -gt 0 ]; then
	cvs add -kb "${added_bin[@]}"
    fi
    if [ ${#added_txt[@]} -gt 0 ]; then
	cvs add "${added_txt[@]}"
    fi
done

{
    # Publish removals, modifications and additions in a single commit
    cd "$cvs_wc"
    cvs ci -m "Update GRUB $version documentation." "${ci_paths[@]}"
}
