function p=lnav_page_record(p,sf)
% Revalidate public structs so editing a previously validated record is safe.
if ~isstruct(p) || ~isscalar(p) || ~all(isfield(p,{'subframe','page','payload'}))
    error('gnss:LnavPage','Expected an explicit page record');
end
original=p;p=gnss.gps_lnav_page(p.subframe,p.page,p.payload);
if isfield(original,'semantic') && ~isfield(original,'validity')
    error('gnss:LnavValidity','Semantic page requires its declared validity');
end
if isfield(original,'validity'),p.validity=lnav_interval(original.validity);end
if isfield(original,'semantic'),p.semantic=original.semantic;end
if p.subframe~=sf,error('gnss:LnavPage','Wrong subframe in page record');end
end
