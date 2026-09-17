import {
  fetchCollection,
  fetchDocument,
  createDocument,
  updateDocument,
  deleteDocument
} from './actions'

export const MODEL = 'ocs_balances';
export const URL = '/TariffBalance';

export const fetchTariffBalances = (params = {}) => {
  return fetchCollection(MODEL, URL, params, { idProperty: 'imsi' });
}

export const fetchTariffBalance = (imsi, params = {}) => {
  return fetchDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}

export const createTariffBalance = (params = {}, data = {}) => {
  return createDocument(MODEL, URL, params, data, { idProperty: 'imsi' });
}

export const updateTariffBalance = (imsi, params = {}, data = {}) => {
  return updateDocument(MODEL, imsi, `${URL}/${imsi}`, params, data, { idProperty: 'imsi' });
}

export const deleteTariffBalance = (imsi, params = {}) => {
  return deleteDocument(MODEL, imsi, `${URL}/${imsi}`, params, { idProperty: 'imsi' });
}
