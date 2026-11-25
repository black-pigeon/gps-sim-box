function test_rinex_invalid()
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
fixture=fileread(fullfile(root,'reference','gps-sdr-sim','brdc0010.22n'));
folder=fullfile(root,'build','matlab-tests');if ~exist(folder,'dir'),mkdir(folder);end
path=fullfile(folder,'invalid.nav');
cleanup=onCleanup(@() delete_if_exists(path));
bad=fixture;bad(1:9)='      NaN';
reject(path,bad);
bad=fixture;bad(1:9)='     3.04';
reject(path,bad);
lines=strsplit(fixture,newline);
header=find(contains(lines,'END OF HEADER'),1);
reject(path,strjoin(lines(1:header+2),newline));
bad=lines;bad{header+1}(10:11)='99';
reject(path,strjoin(bad,newline));
bad=lines;bad{header+1}(23:41)=sprintf('%19s','1+2i');
reject(path,strjoin(bad,newline));
e=gnss.read_rinex_nav(fullfile(root,'reference','gps-sdr-sim','brdc0010.22n'));
e=e(1);e.af0=1+2i;failed=false;
try,gnss.sat_state(e,gnss.gps_time(e.week,e.toe));
catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Complex ephemeris was accepted by the direct orbit API');
fprintf('Malformed/unsupported RINEX rejection tests passed\n');
end

function reject(path,text)
fid=fopen(path,'w');assert(fid>=0);fprintf(fid,'%s',text);fclose(fid);
failed=false;
try,gnss.read_rinex_nav(path);catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Malformed navigation input was accepted');
end

function delete_if_exists(path)
if exist(path,'file'),delete(path);end
end
